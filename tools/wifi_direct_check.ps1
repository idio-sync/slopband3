# Checks whether this Windows PC can run band3's Wi-Fi hotspot (Wi-Fi Direct's
# legacy mode, which src/Lights/hotspot_windows.cpp uses), for the design in
# docs/superpowers/specs/2026-10-25-windows-wifi-hotspot-design.md. Starts a
# network named -Name with -Password, serves a test page on -Port, and every
# few seconds writes down what Windows and the devices that join it show.
# Everything it prints also goes to the report file it names at the end.
# Needs no admin, compiler or band3 build; run it in Windows PowerShell 5.1
# (powershell.exe, not pwsh):
#
#   powershell -ExecutionPolicy Bypass -File tools\wifi_direct_check.ps1
#
# The checklist (what to do while it runs, and what to send back) is
# tools/wifi_direct_check.md.

param(
    [string]$Name = "band3",
    [string]$Password = "band3test",
    [int]$Minutes = 10,
    [int]$Port = 8321,
    [string]$Report = ""
)

$ErrorActionPreference = "Continue"
if (-not $Report) {
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    $Report = Join-Path (Get-Location) "wifi_direct_check-$stamp.txt"
}
"" | Out-File -FilePath $Report -Encoding utf8

function Say([string]$text) {
    $line = "[{0}] {1}" -f (Get-Date -Format "HH:mm:ss"), $text
    Write-Host $line
    $line | Out-File -FilePath $Report -Encoding utf8 -Append
}
function SayBlock([string]$title, $lines) {
    Say "--- $title"
    foreach ($l in @($lines)) {
        $s = "$l".TrimEnd()
        if ($s) { Say "    $s" }
    }
}

# --- the PC

$os = Get-CimInstance Win32_OperatingSystem
Say "Windows: $($os.Caption) $($os.Version) (build $($os.BuildNumber))"
$elevated = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
Say "Running as admin: $elevated (band3 won't be; run this without admin)"
SayBlock "netsh wlan show drivers" (netsh wlan show drivers)
SayBlock "netsh wlan show interfaces (before)" (netsh wlan show interfaces)
$routes = Get-NetRoute -DestinationPrefix "0.0.0.0/0" -ErrorAction SilentlyContinue
if ($routes) {
    SayBlock "Default routes (internet) before" ($routes | ForEach-Object { "$($_.InterfaceAlias) via $($_.NextHop)" })
} else {
    Say "No default route: this PC has no internet connection now (the party case)"
}
$adaptersBefore = @(Get-NetAdapter -IncludeHidden -ErrorAction SilentlyContinue | ForEach-Object { $_.InterfaceIndex })

# --- the network

try {
    $null = [Windows.Devices.WiFiDirect.WiFiDirectAdvertisementPublisher, Windows.Devices, ContentType = WindowsRuntime]
    $null = [Windows.Security.Credentials.PasswordCredential, Windows.Security, ContentType = WindowsRuntime]
} catch {
    Say "PROBLEM: Windows' Wi-Fi Direct types didn't load: $_"
    Say "Report: $Report"
    exit 1
}

$publisher = New-Object Windows.Devices.WiFiDirect.WiFiDirectAdvertisementPublisher
$ad = $publisher.Advertisement
$ad.IsAutonomousGroupOwnerEnabled = $true
$legacy = $ad.LegacySettings
$legacy.IsEnabled = $true
$legacy.Ssid = $Name
$credential = New-Object Windows.Security.Credentials.PasswordCredential
$credential.Password = $Password
$legacy.Passphrase = $credential

Say "Starting Wi-Fi Direct legacy network '$Name' (password '$Password')"
try {
    $publisher.Start()
} catch {
    Say "PROBLEM: Start() threw: $_"
}
$deadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $deadline -and "$($publisher.Status)" -eq "Created") { Start-Sleep -Milliseconds 250 }
Say "Publisher status: $($publisher.Status)"
if ("$($publisher.Status)" -ne "Started") {
    Say "PROBLEM: the network didn't start. Status $($publisher.Status)"
    SayBlock "netsh wlan show interfaces (after)" (netsh wlan show interfaces)
    Say "Report: $Report"
    exit 1
}
Say "Network name Windows reports: '$($publisher.Advertisement.LegacySettings.Ssid)'"
Start-Sleep -Seconds 3

# the adapter Windows made for it: new since the start, or named Wi-Fi Direct
function HotspotAdapters {
    Get-NetAdapter -IncludeHidden -ErrorAction SilentlyContinue | Where-Object {
        $_.Status -eq "Up" -and (($adaptersBefore -notcontains $_.InterfaceIndex) -or
            $_.InterfaceDescription -match "Wi-Fi Direct")
    }
}
$hot = @(HotspotAdapters)
if (-not $hot) {
    Say "PROBLEM: no adapter for the network came up"
} else {
    foreach ($a in $hot) {
        Say "Adapter: '$($a.Name)' / '$($a.InterfaceDescription)' index $($a.InterfaceIndex)"
        $ips = Get-NetIPAddress -InterfaceIndex $a.InterfaceIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue
        foreach ($ip in $ips) { Say "    this PC on it: $($ip.IPAddress)/$($ip.PrefixLength) ($($ip.PrefixOrigin))" }
        $profile = Get-NetConnectionProfile -InterfaceIndex $a.InterfaceIndex -ErrorAction SilentlyContinue
        if ($profile) { Say "    firewall network category: $($profile.NetworkCategory)" }
    }
}
SayBlock "netsh wlan show interfaces (after start)" (netsh wlan show interfaces)
$fw = Get-NetFirewallProfile -ErrorAction SilentlyContinue
if ($fw) {
    SayBlock "Firewall profiles" ($fw | ForEach-Object { "$($_.Name): enabled $($_.Enabled), inbound default $($_.DefaultInboundAction)" })
}

# --- a test page phones open

$listener = $null
try {
    $listener = [System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Any, $Port)
    $listener.Start()
    $addrs = @($hot | ForEach-Object {
        Get-NetIPAddress -InterfaceIndex $_.InterfaceIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue
    } | ForEach-Object { "http://$($_.IPAddress):$Port/" })
    Say "Test page listening on port $Port. From a phone on '$Name', open: $($addrs -join ' or ')"
} catch {
    Say "PROBLEM: the test page couldn't listen on port ${Port}: $_"
}

function ServePending {
    if (-not $listener) { return }
    while ($listener.Pending()) {
        $client = $listener.AcceptTcpClient()
        try {
            $from = $client.Client.RemoteEndPoint.ToString()
            $stream = $client.GetStream()
            $stream.ReadTimeout = 2000
            $buffer = New-Object byte[] 4096
            $read = 0
            try { $read = $stream.Read($buffer, 0, $buffer.Length) } catch {}
            $request = [Text.Encoding]::ASCII.GetString($buffer, 0, $read).Split("`n")[0].Trim()
            Say "PAGE HIT from $from : $request"
            $body = "<html><body style='font-family:sans-serif;font-size:2em'>band3 hotspot check: this phone reached the PC ($from).</body></html>"
            $head = "HTTP/1.1 200 OK`r`nContent-Type: text/html`r`nContent-Length: $([Text.Encoding]::UTF8.GetByteCount($body))`r`nConnection: close`r`n`r`n"
            $bytes = [Text.Encoding]::UTF8.GetBytes($head + $body)
            $stream.Write($bytes, 0, $bytes.Length)
        } catch {
            Say "page request failed: $_"
        } finally {
            $client.Close()
        }
    }
}

# --- watch it

$end = (Get-Date).AddMinutes($Minutes)
$seen = @{}
$lastStatus = "Started"
Say "Watching for $Minutes minutes. Join '$Name' from a phone and a Stage Kit now (see the checklist)."
while ((Get-Date) -lt $end) {
    ServePending
    $status = "$($publisher.Status)"
    if ($status -ne $lastStatus) {
        Say "PUBLISHER STATUS CHANGED: $lastStatus -> $status"
        $lastStatus = $status
    }
    foreach ($a in @(HotspotAdapters)) {
        $neighbors = Get-NetNeighbor -InterfaceIndex $a.InterfaceIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue |
            Where-Object { $_.State -in "Reachable", "Stale", "Delay", "Probe", "Permanent" -and $_.LinkLayerAddress -notmatch "^(FF-){5}FF$|^01-00-5E|^00-00-00-00-00-00$" }
        foreach ($n in $neighbors) {
            $key = "$($n.IPAddress) $($n.LinkLayerAddress)"
            if (-not $seen.ContainsKey($key)) {
                $seen[$key] = $true
                Say "DEVICE JOINED: $($n.IPAddress) (MAC $($n.LinkLayerAddress))"
            }
        }
    }
    Start-Sleep -Milliseconds 500
}

# --- done

SayBlock "netsh wlan show interfaces (end)" (netsh wlan show interfaces)
Say "Devices seen: $($seen.Count)"
if ($listener) { $listener.Stop() }
$publisher.Stop()
Start-Sleep -Seconds 1
Say "Publisher status after Stop: $($publisher.Status)"
Say "Report: $Report"
