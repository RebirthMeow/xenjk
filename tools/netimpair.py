"""netimpair: a localhost UDP relay that adds seeded delay, jitter, loss, reordering, stalls and a packet-size
ceiling between a game client and server (netcode design, Layer 0; ledger NET-165).

    python -I tools/netimpair.py --server 127.0.0.1:29070 --listen 29170 --profile jitter100 --log OUT_DIR
    (then in the client: connect 127.0.0.1:29170)

    python -I tools/netimpair.py --list-profiles

Every client address that sends to the listen port gets its own upstream socket and its own link, so the server sees
each client at a distinct local port; Q3's qport keeps the connection across that. Each link has two pipes, up
(client to server) and down (server to client), each with its own random stream drawn from --seed, the link's number
and the direction. Given the same packets in the same order, a pipe makes the same decisions: the seed fixes the
impairment, not the game.

What a pipe does to one packet, in this order:
1. size above --mtu: dropped (a path that drops what it would have to fragment);
2. loss: dropped with probability --loss;
3. delay: --delay ms plus a normal sample of standard deviation --jitter, never below zero;
4. reorder: with probability --reorder the packet takes --reorder-ms more and is exempt from ordering; every other
   packet leaves no earlier than the one before it (links keep order unless told otherwise);
5. stall: from --stall-every (min,max seconds, drawn per stall) a hold of --stall-ms begins; a packet that would leave
   during a hold leaves when it ends, so a stall releases as a burst.

Delays are one-way. A profile's round trip is twice its delay; its jitter is per direction.

The relay also reads the netchan header (first four bytes, little endian: -1 connectionless, bit 31 fragment) and
counts fragments per direction: a snapshot split into fragments is the stock fault NET-041.

--log DIR writes summary.json at exit (counts, bytes, fragment counts, the delay asked for and achieved, release
lateness) and, with --packet-log, packets.csv with one row per packet. --duration stops after that many seconds;
otherwise Ctrl+C stops it.
"""
import argparse
import csv
import ctypes
import heapq
import json
import os
import random
import select
import socket
import struct
import sys
import threading
import time
from pathlib import Path

# One-way values. jitter is the per-direction standard deviation, so a round trip's is about jitter * 1.41.
PROFILES = {
    'lan':       dict(delay=0,  jitter=0,   loss=0,    mtu=0,    stall_ms=0,   note='no impairment; checks the relay itself'),
    'clean50':   dict(delay=25, jitter=0,   loss=0,    mtu=0,    stall_ms=0,   note='50 ms round trip, clean'),
    'clean100':  dict(delay=50, jitter=0,   loss=0,    mtu=0,    stall_ms=0,   note='100 ms round trip, clean'),
    'jitter100': dict(delay=50, jitter=5.7, loss=0,    mtu=0,    stall_ms=0,   note='100 ms round trip, 8 ms round-trip jitter'),
    'stall100':  dict(delay=50, jitter=5.7, loss=0.005, mtu=0,   stall_ms=180, stall_every=(3.0, 8.0),
                      note='100 ms noisy: 8 ms jitter, 0.5% loss, a 180 ms hold every 3 to 8 s'),
    'mtu1280':   dict(delay=25, jitter=0,   loss=0,    mtu=1280, stall_ms=0,   note='50 ms round trip, packets over 1,280 bytes dropped'),
}
DEFAULTS = dict(delay=0, jitter=0, loss=0, mtu=0, reorder=0, reorder_ms=10, stall_ms=0, stall_every=(3.0, 8.0))
FRAGMENT_BIT = 0x80000000


def packet_kind(data):
    """'connectionless', 'fragment', 'whole', or 'short' from the netchan header."""
    if len(data) < 4:
        return 'short'
    seq = struct.unpack_from('<I', data)[0]
    if seq == 0xFFFFFFFF:
        return 'connectionless'
    return 'fragment' if seq & FRAGMENT_BIT else 'whole'


class Pipe:
    """One direction of one link: decides each packet's fate and release time. Times are seconds."""

    def __init__(self, params, seed, name, start):
        self.p = params
        self.name = name
        self.rng = random.Random(seed)
        self.stall_rng = random.Random(seed ^ 0x5A17)
        self.last_release = 0.0
        self.stall_start = self.stall_end = None
        if params['stall_ms'] > 0:
            self.stall_start = start + self.stall_rng.uniform(*params['stall_every'])
            self.stall_end = self.stall_start + params['stall_ms'] / 1000
        self.stats = dict(packets=0, bytes=0, sent=0, lost=0, mtu_dropped=0, reordered=0, stalled=0,
                          fragment=0, connectionless=0, whole=0, short=0)
        self.asked = []   # delay asked for per sent packet, ms
        self.late = []    # release lateness per sent packet, ms (filled by the sender)

    def _advance_stall(self, t):
        while self.stall_end is not None and t >= self.stall_end:
            self.stall_start = self.stall_end + self.stall_rng.uniform(*self.p['stall_every'])
            self.stall_end = self.stall_start + self.p['stall_ms'] / 1000

    def decide(self, t, data):
        """Return the release time, or None when the packet is dropped, and a verdict word."""
        p, s = self.p, self.stats
        s['packets'] += 1
        s['bytes'] += len(data)
        s[packet_kind(data)] += 1
        # Draw the same numbers for every packet whatever happens to it, so one drop does not shift later decisions.
        r_loss, r_reorder, r_jitter = self.rng.random(), self.rng.random(), self.rng.gauss(0.0, 1.0)
        if p['mtu'] and len(data) > p['mtu']:
            s['mtu_dropped'] += 1
            return None, 'mtu'
        if r_loss < p['loss']:
            s['lost'] += 1
            return None, 'lost'
        release = t + max(0.0, p['delay'] + p['jitter'] * r_jitter) / 1000
        verdict = 'sent'
        reordered = r_reorder < p['reorder']
        if reordered:
            release += p['reorder_ms'] / 1000
        self._advance_stall(t)
        if self.stall_start is not None and self.stall_start <= release < self.stall_end:
            release = self.stall_end
            s['stalled'] += 1
            verdict = 'stalled'
        if reordered:
            s['reordered'] += 1
            verdict = 'reordered'
        else:
            release = max(release, self.last_release)
            self.last_release = release
        s['sent'] += 1
        self.asked.append((release - t) * 1000)
        return release, verdict


def pipe_seed(seed, link, direction):
    """A pipe's stream, the same in every process (hash() of a string is not)."""
    return (seed * 1000003 + link * 2 + direction) & 0xFFFFFFFF


def percentiles(values, points=(50, 90, 99, 100)):
    if not values:
        return {}
    v = sorted(values)
    return {f'p{q}': round(v[min(len(v) - 1, int(len(v) * q / 100))], 3) for q in points}


class HighResTimer:
    """Raise the Windows timer resolution to 1 ms while the relay runs (sleep then wakes within about a millisecond)."""

    def __enter__(self):
        self.on = False
        if os.name == 'nt':
            try:
                self.on = ctypes.windll.winmm.timeBeginPeriod(1) == 0
            except OSError:
                pass
        return self

    def __exit__(self, *exc):
        if self.on:
            ctypes.windll.winmm.timeEndPeriod(1)


class Relay:
    def __init__(self, listen, server, params, seed, packet_log=None):
        self.server = server
        self.params = params
        self.seed = seed
        self.start = time.perf_counter()
        self.start_wall = time.time()   # packets.csv times are ms after this, so outside events can be lined up
        self.front = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.front.bind(listen)
        self.listen = self.front.getsockname()
        self.links = {}      # client address -> link dict
        self.by_sock = {}    # upstream socket -> link dict
        self.heap = []
        self.order = 0
        self.cond = threading.Condition()
        self.stop = threading.Event()
        self.packet_log = packet_log
        self.stop_file = None
        self.rows = []

    def link_for(self, addr):
        link = self.links.get(addr)
        if link is None:
            n = len(self.links)
            up = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            up.bind(('127.0.0.1', 0))
            link = dict(n=n, client=addr, sock=up,
                        up=Pipe(self.params, pipe_seed(self.seed, n, 0), 'up', self.start),
                        down=Pipe(self.params, pipe_seed(self.seed, n, 1), 'down', self.start))
            self.links[addr] = link
            self.by_sock[up] = link
        return link

    def enqueue(self, link, pipe, data, sock, dest):
        t = time.perf_counter()
        release, verdict = pipe.decide(t, data)
        if self.packet_log is not None:
            self.rows.append([round((t - self.start) * 1000, 3), link['n'], pipe.name, len(data), packet_kind(data),
                              verdict, None if release is None else round((release - t) * 1000, 3)])
        if release is None:
            return
        with self.cond:
            heapq.heappush(self.heap, (release, self.order, data, sock, dest, pipe))
            self.order += 1
            self.cond.notify()

    def receive_loop(self):
        while not self.stop.is_set():
            socks = [self.front] + list(self.by_sock)
            ready, _, _ = select.select(socks, [], [], 0.05)
            for s in ready:
                try:
                    data, addr = s.recvfrom(65536)
                except (ConnectionResetError, OSError):
                    continue    # Windows reports an ICMP port-unreachable as a reset on the next receive
                if s is self.front:
                    link = self.link_for(addr)
                    self.enqueue(link, link['up'], data, link['sock'], self.server)
                else:
                    link = self.by_sock[s]
                    self.enqueue(link, link['down'], data, self.front, link['client'])

    def send_loop(self):
        while not self.stop.is_set():
            with self.cond:
                if not self.heap:
                    self.cond.wait(0.05)
                    continue
                due = self.heap[0][0]
            wait = due - time.perf_counter()
            if wait > 0.002:
                time.sleep(min(wait - 0.0015, 0.001))   # short naps: an earlier packet may arrive meanwhile
                continue
            while time.perf_counter() < due:
                time.sleep(0)   # yields the interpreter lock, so the receiver still stamps arrivals on time
            with self.cond:
                if not self.heap or self.heap[0][0] != due:
                    continue
                _, _, data, sock, dest, pipe = heapq.heappop(self.heap)
            try:
                sock.sendto(data, dest)
            except OSError:
                pass
            pipe.late.append((time.perf_counter() - due) * 1000)

    def run(self, duration=None):
        threads = [threading.Thread(target=self.receive_loop, daemon=True),
                   threading.Thread(target=self.send_loop, daemon=True)]
        for th in threads:
            th.start()
        try:
            end = None if duration is None else time.perf_counter() + duration
            while end is None or time.perf_counter() < end:
                if self.stop_file and os.path.exists(self.stop_file):
                    break	# asked to stop: end as at the duration, so the summary is written
                time.sleep(0.1)
        except KeyboardInterrupt:
            pass
        self.stop.set()
        for th in threads:
            th.join(1.0)
        for s in [self.front] + list(self.by_sock):
            s.close()

    def summary(self, profile):
        out = dict(profile=profile, params={k: v for k, v in self.params.items() if k != 'note'}, seed=self.seed,
                   listen=f'{self.listen[0]}:{self.listen[1]}', server=f'{self.server[0]}:{self.server[1]}',
                   start_wall=self.start_wall, seconds=round(time.perf_counter() - self.start, 3), links=[])
        for link in self.links.values():
            entry = dict(n=link['n'], client=f"{link['client'][0]}:{link['client'][1]}")
            for name in ('up', 'down'):
                pipe = link[name]
                entry[name] = dict(pipe.stats, delay_asked_ms=percentiles(pipe.asked),
                                   release_late_ms=percentiles(pipe.late))
            out['links'].append(entry)
        return out


def parse_addr(text, default_host='127.0.0.1'):
    host, _, port = text.rpartition(':')
    return (host or default_host, int(port))


def build_params(args):
    params = dict(DEFAULTS)
    if args.profile:
        params.update(PROFILES[args.profile])
    for key in ('delay', 'jitter', 'loss', 'mtu', 'reorder', 'reorder_ms', 'stall_ms'):
        value = getattr(args, key)
        if value is not None:
            params[key] = value
    if args.stall_every:
        lo, _, hi = args.stall_every.partition(',')
        params['stall_every'] = (float(lo), float(hi or lo))
    return params


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--server', default='127.0.0.1:29070', help='the game server, host:port (localhost only)')
    ap.add_argument('--listen', default='29170', help='port (or host:port) the client connects to')
    ap.add_argument('--profile', choices=sorted(PROFILES), help='a named profile; flags below override it')
    ap.add_argument('--delay', type=float, help='one-way delay, ms')
    ap.add_argument('--jitter', type=float, help='one-way jitter standard deviation, ms')
    ap.add_argument('--loss', type=float, help='loss probability per packet, 0..1')
    ap.add_argument('--mtu', type=int, help='drop packets larger than this many bytes (0 off)')
    ap.add_argument('--reorder', type=float, help='probability a packet is held back and released out of order')
    ap.add_argument('--reorder-ms', type=float, help='extra delay of a reordered packet, ms')
    ap.add_argument('--stall-ms', type=float, help='length of each hold, ms (0 off)')
    ap.add_argument('--stall-every', help='seconds between holds, min,max')
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--duration', type=float, help='stop after this many seconds')
    ap.add_argument('--stop-file', help='stop, writing the summary, once this file exists (2026-12-09)')
    ap.add_argument('--log', help='directory for summary.json (and packets.csv)')
    ap.add_argument('--packet-log', action='store_true', help='also write one row per packet')
    ap.add_argument('--list-profiles', action='store_true')
    args = ap.parse_args(argv)
    if args.list_profiles:
        for name, p in PROFILES.items():
            print(f'{name:10} {p["note"]}')
        return 0
    server = parse_addr(args.server)
    listen = parse_addr(args.listen if ':' in args.listen else ':' + args.listen)
    for host in (server[0], listen[0]):
        if host not in ('127.0.0.1', 'localhost'):
            ap.error('localhost only: the relay is for local test worlds')
    params = build_params(args)
    relay = Relay(listen, server, params, args.seed, packet_log=[] if args.packet_log else None)
    relay.stop_file = args.stop_file
    print(f'netimpair: {relay.listen[0]}:{relay.listen[1]} -> {server[0]}:{server[1]} '
          f'profile={args.profile or "custom"} seed={args.seed}', flush=True)
    with HighResTimer():
        relay.run(args.duration)
    summary = relay.summary(args.profile or 'custom')
    if args.log:
        out = Path(args.log)
        out.mkdir(parents=True, exist_ok=True)
        (out / 'summary.json').write_text(json.dumps(summary, indent=1), encoding='utf-8')
        if args.packet_log:
            with open(out / 'packets.csv', 'w', newline='', encoding='utf-8') as f:
                w = csv.writer(f)
                w.writerow(['ms', 'link', 'dir', 'bytes', 'kind', 'verdict', 'delay_ms'])
                w.writerows(relay.rows)
    for link in summary['links']:
        for name in ('up', 'down'):
            s = link[name]
            print(f"link {link['n']} {name:4} packets={s['packets']} sent={s['sent']} lost={s['lost']} "
                  f"mtu={s['mtu_dropped']} stalled={s['stalled']} fragments={s['fragment']} "
                  f"late={s['release_late_ms']}", flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
