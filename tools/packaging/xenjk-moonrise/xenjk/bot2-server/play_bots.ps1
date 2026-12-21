# Play CTF on Kejim against seven Bot2 bots. Started by GameData\Bot2-Kejim.cmd.
# A hidden XenJK dedicated server on 127.0.0.1 runs the bots (their strafe-hop search runs only on a dedicated
# server), the XenJK client connects to it, and the server is asked to quit when the client exits.
# The server writes only under xenjk\bot2-server\home; the client writes to GameData\xenjk as XenJK.cmd does.
param(
    [string]$Map = 'kejim',
    [int]$Port = 29170,
    [string[]]$ClientArgs = @(),
    [switch]$Log,
    [int]$EdgeCap = 20000
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$mod = Split-Path -Parent $here
$GameData = Split-Path -Parent $mod
$bin = Join-Path $GameData 'xenjk-bin'
$serverExe = Join-Path $bin 'xenjkded.x86_64.exe'
$client = Join-Path $bin 'xenjk.x86_64.exe'
$cfg = Join-Path $here "$Map.cfg"
$home_ = Join-Path $here 'home'
$game = Join-Path $home_ 'xenjk'

function Stop-WithMessage([string]$text) {
    Add-Type -AssemblyName System.Windows.Forms
    [void][System.Windows.Forms.MessageBox]::Show($text, 'XenJK Bot2 Kejim')
    exit 1
}

# Kejim is a community CTF map (mp/ctf_kejim, "Kejim Streets"), not part of Jedi Academy and not in this package.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$found = $false
foreach ($pk3 in Get-ChildItem (Join-Path $GameData 'base') -Filter '*.pk3' -ErrorAction SilentlyContinue) {
    try {
        $zip = [System.IO.Compression.ZipFile]::OpenRead($pk3.FullName)
        try { if ($zip.Entries | Where-Object { $_.FullName -ieq 'maps/mp/ctf_kejim.bsp' }) { $found = $true } }
        finally { $zip.Dispose() }
    } catch { }
    if ($found) { break }
}
if (-not $found) {
    Stop-WithMessage ("The Kejim map (maps/mp/ctf_kejim.bsp) was not found in any pk3 in`n$(Join-Path $GameData 'base')`n`n" +
        "It is a community map and is not included with XenJK. Put ctf_kejim.pk3 in GameData\base and start again.")
}

# Learned hops carry from game to game: the server writes its graph at a clean exit and loads it at the next start.
# A graph past $EdgeCap edges starts again from the map's geometry, so the planner's search cost stays bounded. The
# guide and the bot files are copied in at every start.
foreach ($sub in 'bot2-graph', 'scripts', 'botfiles') { New-Item -ItemType Directory -Force (Join-Path $game $sub) | Out-Null }
Copy-Item (Join-Path $here 'seed\*.guide') (Join-Path $game 'bot2-graph') -Force
# A first start begins from the hops learned in earlier Kejim games (seed\*_g750_s250.txt); later starts keep their own.
Get-ChildItem (Join-Path $here 'seed') -Filter '*.txt' | ForEach-Object {
    $learned = Join-Path (Join-Path $game 'bot2-graph') $_.Name
    if (-not (Test-Path $learned)) { Copy-Item $_.FullName $learned }
}
Get-ChildItem (Join-Path $game 'bot2-graph') -Filter '*.txt' | ForEach-Object {
    $head = Get-Content $_.FullName -TotalCount 1
    if ($head -match ' edges=(\d+)' -and [int]$Matches[1] -gt $EdgeCap) { Remove-Item $_.FullName -Force }
}
Copy-Item (Join-Path $here 'files\scripts\*') (Join-Path $game 'scripts') -Force
Copy-Item (Join-Path $here 'files\botfiles\*') (Join-Path $game 'botfiles') -Force
Copy-Item $cfg (Join-Path $game 'play_bots.cfg') -Force

# A server left over from a crashed client still holds the port: end it first (only this server, on this port).
Get-CimInstance Win32_Process -Filter "Name = 'xenjkded.x86_64.exe'" |
    Where-Object { $_.CommandLine -like "*net_port $Port*" -and $_.CommandLine -like "*$home_*" } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force }

$rcon = [guid]::NewGuid().ToString('N')
$serverArgs = @('+set', 'fs_basepath', "`"$GameData`"", '+set', 'fs_homepath', "`"$home_`"", '+set', 'fs_game', 'xenjk',
                '+set', 'dedicated', '1', '+set', 'net_ip', '127.0.0.1', '+set', 'net_port', "$Port", '+set', 'rconpassword', $rcon,
                '+set', 'logfile', $(if ($Log) { '1' } else { '0' }), '+exec', 'play_bots.cfg')
$server = Start-Process -FilePath $serverExe -ArgumentList $serverArgs -WorkingDirectory $bin -WindowStyle Hidden -PassThru
try {
    # The client joins the smaller team (g_teamAutoJoin), so it connects once the seven bots are in and red has the
    # free seat. The server is asked for its player list (getstatus) every half second, for at most 30 seconds.
    $udp = New-Object System.Net.Sockets.UdpClient
    $udp.Client.ReceiveTimeout = 500
    $ask = [byte[]](255, 255, 255, 255) + [System.Text.Encoding]::ASCII.GetBytes('getstatus')
    $deadline = (Get-Date).AddSeconds(30)
    $players = 0
    while ((Get-Date) -lt $deadline -and $players -lt 7) {
        if ($server.HasExited) {
            Stop-WithMessage "The bot server stopped at start (code $($server.ExitCode)). Run Bot2-Kejim.cmd -Log and read`n$(Join-Path $game 'qconsole.log')"
        }
        try {
            [void]$udp.Send($ask, $ask.Length, '127.0.0.1', $Port)
            $from = New-Object System.Net.IPEndPoint ([System.Net.IPAddress]::Any, 0)
            $reply = [System.Text.Encoding]::ASCII.GetString($udp.Receive([ref]$from))
            $players = @($reply -split "`n" | Where-Object { $_ -match '^\d+ \d+ "' }).Count
        } catch { }
        if ($players -lt 7) { Start-Sleep -Milliseconds 500 }
    }
    $udp.Close()
    # The same settings as XenJK.cmd, then connect.
    $args_ = @('+set', 'fs_basepath', "`"$GameData`"", '+set', 'fs_homepath', "`"$GameData`"", '+set', 'fs_game', 'xenjk',
               '+set', 'fs_stockUi', '1', '+set', 'cl_renderer', 'rd-vulkan') +
             $ClientArgs + @('+connect', "127.0.0.1:$Port")
    $player = Start-Process -FilePath $client -ArgumentList $args_ -WorkingDirectory $bin -PassThru
    $player.WaitForExit()
}
finally {
    if (-not $server.HasExited) {
        # Asked to quit, the server writes the learned graph (a forced stop writes nothing).
        try {
            $udp = New-Object System.Net.Sockets.UdpClient
            $packet = [byte[]](255, 255, 255, 255) + [System.Text.Encoding]::ASCII.GetBytes("rcon $rcon quit")
            [void]$udp.Send($packet, $packet.Length, '127.0.0.1', $Port)
            $udp.Close()
            [void]$server.WaitForExit(10000)
        } catch { }
        if (-not $server.HasExited) { Stop-Process -Id $server.Id -Force }
    }
}
