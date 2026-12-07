"""Tests for the impairment relay: the pipe's decisions offline, then a short loopback round trip."""
import socket
import statistics
import struct
import threading
import time
import unittest

from netimpair import DEFAULTS, PROFILES, HighResTimer, Pipe, Relay, packet_kind, pipe_seed


def params(**over):
    p = dict(DEFAULTS)
    p.update(over)
    return p


def whole(n=100):
    return struct.pack('<I', 7) + bytes(n - 4)


class PipeTests(unittest.TestCase):
    def test_packet_kind_reads_the_netchan_header(self):
        self.assertEqual(packet_kind(b'\xff\xff\xff\xffgetinfo'), 'connectionless')
        self.assertEqual(packet_kind(struct.pack('<I', 5 | 0x80000000) + b'x'), 'fragment')
        self.assertEqual(packet_kind(struct.pack('<I', 5) + b'x'), 'whole')
        self.assertEqual(packet_kind(b'ab'), 'short')

    def test_every_packet_kind_is_counted(self):
        pipe = Pipe(params(), 2, 'down', 0.0)
        for data in (struct.pack('<i', -1) + b'getinfo', struct.pack('<I', 5 | 0x80000000) + bytes(1304), whole(), b'ab'):
            pipe.decide(0.0, data)
        self.assertEqual([pipe.stats[k] for k in ('connectionless', 'fragment', 'whole', 'short')], [1, 1, 1, 1])

    def test_mtu_drops_only_larger_packets(self):
        pipe = Pipe(params(mtu=1280), 1, 'up', 0.0)
        self.assertIsNone(pipe.decide(0.0, whole(1281))[0])
        self.assertIsNotNone(pipe.decide(0.0, whole(1280))[0])
        self.assertEqual(pipe.stats['mtu_dropped'], 1)

    def test_loss_rate_is_close_to_asked(self):
        pipe = Pipe(params(loss=0.1), 3, 'up', 0.0)
        for i in range(20000):
            pipe.decide(i * 0.001, whole())
        self.assertAlmostEqual(pipe.stats['lost'] / 20000, 0.1, delta=0.01)

    def test_jitter_never_reorders_unless_asked(self):
        pipe = Pipe(params(delay=50, jitter=20), 4, 'down', 0.0)
        releases = [pipe.decide(i * 0.004, whole())[0] for i in range(2000)]
        self.assertEqual(releases, sorted(releases))
        self.assertTrue(all(r >= i * 0.004 for i, r in enumerate(releases)))

    def test_reordered_packets_leave_after_later_ones(self):
        pipe = Pipe(params(delay=10, reorder=0.2, reorder_ms=30), 5, 'up', 0.0)
        out = [(pipe.decide(i * 0.008, whole()), i) for i in range(500)]
        order = [i for (rel, _), i in sorted(((r, v), i) for (r, v), i in out)]
        self.assertNotEqual(order, sorted(order))
        self.assertGreater(pipe.stats['reordered'], 50)

    def test_stall_releases_a_burst_at_its_end(self):
        pipe = Pipe(params(delay=0, stall_ms=180, stall_every=(1.0, 1.0)), 6, 'up', 0.0)
        held = [pipe.decide(1.0 + i * 0.008, whole())[0] for i in range(20)]   # 1.000 .. 1.152, inside the hold
        self.assertTrue(all(abs(r - 1.18) < 1e-9 for r in held))
        after = pipe.decide(1.2, whole())[0]
        self.assertAlmostEqual(after, 1.2)
        self.assertEqual(pipe.stats['stalled'], 20)

    def test_same_seed_same_decisions(self):
        def run(seed):
            pipe = Pipe(dict(DEFAULTS, **PROFILES['stall100']), seed, 'up', 0.0)
            return [pipe.decide(i * 0.008, whole()) for i in range(3000)]
        self.assertEqual(run(9), run(9))
        self.assertNotEqual(run(9), run(10))

    def test_pipe_seeds_are_fixed_numbers(self):
        self.assertEqual(pipe_seed(1, 0, 0), 1000003)
        self.assertNotEqual(pipe_seed(1, 0, 0), pipe_seed(1, 0, 1))


class LoopbackTests(unittest.TestCase):
    """A UDP echo server behind the relay: the round trip should be twice the one-way delay."""

    def round_trips(self, profile, count=150, gap=0.008):
        echo = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        echo.bind(('127.0.0.1', 0))
        stop = threading.Event()

        def serve():
            echo.settimeout(0.05)
            while not stop.is_set():
                try:
                    data, addr = echo.recvfrom(2048)
                except OSError:
                    continue
                echo.sendto(data, addr)
        threading.Thread(target=serve, daemon=True).start()
        relay = Relay(('127.0.0.1', 0), echo.getsockname(), dict(DEFAULTS, **PROFILES[profile]), 1)
        runner = threading.Thread(target=relay.run, kwargs=dict(duration=count * gap + 1.0), daemon=True)
        client = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        client.settimeout(1.0)
        rtts = []

        def read():
            while len(rtts) < count:
                try:
                    data = client.recv(2048)
                except OSError:
                    return
                rtts.append((time.perf_counter() - struct.unpack('<Id', data)[1]) * 1000)
        reader = threading.Thread(target=read, daemon=True)
        with HighResTimer():
            runner.start()
            reader.start()
            for i in range(count):
                client.sendto(struct.pack('<Id', i, time.perf_counter()), relay.listen)
                time.sleep(gap)
            reader.join(1.5)
            runner.join()
        stop.set()
        client.close()
        echo.close()
        return rtts, relay

    def test_clean50_round_trip(self):
        rtts, relay = self.round_trips('clean50')
        self.assertGreater(len(rtts), 140)
        self.assertAlmostEqual(statistics.median(rtts), 50.0, delta=3.0)
        self.assertLess(max(rtts), 60.0)
        late = relay.summary('clean50')['links'][0]['up']['release_late_ms']
        self.assertLess(late['p90'], 2.0)


if __name__ == '__main__':
    unittest.main()
