# Play free-for-all against Bot2 FFA hunters on Beauclair: a hidden 64-bit dedicated server on 127.0.0.1 runs the
# hunters with its own game DLL (ffa\jampgamex86_64.dll, copied into its home each launch; the installed
# base\jampgamex86_64.dll is not used or changed), the 64-bit client connects with Play_Beauclair's settings once the
# server answers, and the server ends when the client exits. Started by Play_Bots_Beauclair.bat.
# Writes only under bot2-server\home-ffa (the server's fs_homepath). The city's graph is built at the first launch
# (about half a minute) and kept in home-ffa\base\bot2-graph for the next.
param(
    [int]$Port = 29171,
    [string]$GameData = (Split-Path -Parent $PSScriptRoot),
    [string]$ServerExe = '',
    [string[]]$ClientArgs = @(),
    [string]$ClientWindow = 'Normal',
    [int]$ReadySeconds = 300,
    [switch]$Log
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
if (-not $ServerExe) { $ServerExe = Join-Path $GameData 'bin64\xenjkded.x86_64.exe' }
$client = Join-Path $GameData 'bin64\xenjk.x86_64.exe'
$home_ = Join-Path $here 'home-ffa'
$base = Join-Path $home_ 'base'

# A server left over from a crashed client still holds the port: end it first, but only this launcher's own (the
# same executable, this fixture's fs_homepath and exactly this port). Anything else on the port is refused untouched,
# before anything is staged.
$exeFull = [System.IO.Path]::GetFullPath($ServerExe)
$portPattern = "net_port\s+`"?$Port`"?(\s|$)"
$homePattern = "fs_homepath\s+`"?" + [regex]::Escape($home_) + "`"?(\s|$)"
$owned = @(Get-CimInstance Win32_Process -Filter "Name = 'xenjkded.x86_64.exe'" | Where-Object {
    $_.ExecutablePath -and ([System.IO.Path]::GetFullPath($_.ExecutablePath) -eq $exeFull) -and
    ($_.CommandLine -match $portPattern) -and ($_.CommandLine -match $homePattern) })
foreach ($p in $owned) { Stop-Process -Id $p.ProcessId -Force; Wait-Process -Id $p.ProcessId -Timeout 10 -ErrorAction SilentlyContinue }
$holders = @(Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue)
if ($holders.Count) { throw "UDP port $Port is in use by process $($holders[0].OwningProcess), not a server this launcher started; pass -Port with a free port" }

foreach ($sub in 'bot2-graph', 'scripts', 'botfiles') { New-Item -ItemType Directory -Force (Join-Path $base $sub) | Out-Null }
Copy-Item (Join-Path $here 'files\scripts\*') (Join-Path $base 'scripts') -Force
Copy-Item (Join-Path $here 'files\botfiles\*') (Join-Path $base 'botfiles') -Force
Copy-Item (Join-Path $here 'ffa\bot2_ffa.bot') (Join-Path $base 'scripts') -Force
Copy-Item (Join-Path $here 'ffa\jampgamex86_64.dll') (Join-Path $base 'jampgamex86_64.dll') -Force
Copy-Item (Join-Path $here 'ffa\w3_city_ffa.cfg') (Join-Path $base 'play_ffa.cfg') -Force


# The server answers a getstatus packet once the map has loaded.
function Test-ServerUp {
    $udp = New-Object System.Net.Sockets.UdpClient
    try {
        $udp.Client.ReceiveTimeout = 1000
        $packet = [byte[]](255, 255, 255, 255) + [System.Text.Encoding]::ASCII.GetBytes('getstatus')
        [void]$udp.Send($packet, $packet.Length, '127.0.0.1', $Port)
        $from = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0)
        return $udp.Receive([ref]$from).Length -gt 0
    } catch { return $false } finally { $udp.Close() }
}

$serverArgs = @('+set', 'fs_basepath', "`"$GameData`"", '+set', 'fs_homepath', "`"$home_`"", '+set', 'fs_game', 'base',
                '+set', 'dedicated', '1', '+set', 'net_ip', '127.0.0.1', '+set', 'net_port', "$Port",
                '+set', 'logfile', $(if ($Log) { '2' } else { '0' }), '+exec', 'play_ffa.cfg')
$server = Start-Process -FilePath $ServerExe -ArgumentList $serverArgs -WorkingDirectory $here -WindowStyle Hidden -PassThru
try {
    $t0 = Get-Date
    while (-not (Test-ServerUp)) {
        if ($server.HasExited) { throw "the bot server exited at start (code $($server.ExitCode)); run with -Log and read bot2-server\home-ffa\base\qconsole.log" }
        if (((Get-Date) - $t0).TotalSeconds -gt $ReadySeconds) { throw "the bot server did not answer in $ReadySeconds s" }
        Start-Sleep -Seconds 1
    }
    # Play_Beauclair.bat's client settings (map-load settings for the city's scene).
    $args_ = @('+set', 'fs_basepath', "`"$GameData`"", '+set', 'cl_renderer', 'rd-vulkan', '+set', 'r_cloth', '1',
               '+set', 'r_clothProfile', '1', '+set', 'r_sceneTerrainPush', '1', '+set', 'r_sceneLodBias', '2',
               '+set', 'r_sceneSpecAA', '0.18', '+set', 'r_sceneVrs', '"150 150 150"', '+set', 'r_sceneHideBand', '8',
               '+set', 'r_sceneCycle', '96', '+set', 'r_sceneTreeWindShadows', '2', '+set', 'r_sceneShadowNearReach', '800',
               '+set', 'r_ssaoWorld', '0', '+set', 'r_charLinear', '3', '+set', 'r_charHairNorm', '1',
               '+set', 'r_charHairOcc', '1', '+set', 'r_charHairOccAmbient', '1', '+set', 'r_sceneWaterChars', '1') +
             $ClientArgs + @('+connect', "127.0.0.1:$Port")
    $game = Start-Process -FilePath $client -ArgumentList $args_ -WorkingDirectory (Split-Path -Parent $client) -WindowStyle $ClientWindow -PassThru
    $game.WaitForExit()
}
finally {
    if (-not $server.HasExited) { Stop-Process -Id $server.Id -Force }
}
