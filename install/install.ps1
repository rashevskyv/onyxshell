# onyxshell installer: puts every part on the Switch over FTP.
# Run install.bat (double-click), or: powershell -ExecutionPolicy Bypass -File install.ps1 [-Ip 192.168.1.20] [-Port 5000]
#
# Takes the release files that sit next to this script. If they are missing, downloads the latest release from GitHub.
# On the Switch: open an FTP server first (Sphaira: FTP on; or ftpd). The changes take effect after a reboot.
param([string]$Ip = "", [int]$Port = 5000)

$ErrorActionPreference = "Stop"
trap { Write-Host ""; Write-Host $_.Exception.Message -ForegroundColor Red; exit 1 }
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
$Repo = "rashevskyv/onyxshell"

# release file -> places on the SD card
$Parts = @(
    @{ File = "onyxcore.nsp";           To = @("/atmosphere/contents/0100000000001000/exefs.nsp") },
    @{ File = "onyxoverlay.nsp";        To = @("/atmosphere/contents/010000000000100C/exefs.nsp") },
    @{ File = "onyxloader.nsp";         To = @("/atmosphere/contents/0100000000001009/exefs.nsp", "/config/onyxshell/onyxloader.nsp") },
    @{ File = "onyxshell-switcher.nro"; To = @("/switch/onyxshell/onyxshell.nro") },
    @{ File = "onyxshell.nro";          To = @("/config/onyxshell/onyxshell.nro") }
)

function Step($text) { Write-Host "  $text" }

# ---------- files ----------
$Missing = $Parts | Where-Object { -not (Test-Path (Join-Path $Here $_.File)) }
if ($Missing) {
    Write-Host "Downloading the latest release from GitHub..."
    $Release = Invoke-RestMethod "https://api.github.com/repos/$Repo/releases/latest" -Headers @{ "User-Agent" = "onyxshell-installer" }
    $Dir = Join-Path $env:TEMP ("onyxshell-" + [Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $Dir | Out-Null
    $Name = "onyxshell-" + $Release.tag_name.TrimStart("v") + ".zip"
    $Asset = $Release.assets | Where-Object { $_.name -eq $Name }
    if (-not $Asset) { throw "Missing release archive: $Name" }
    $Zip = Join-Path $Dir $Name
    Invoke-WebRequest $Asset.browser_download_url -OutFile $Zip -UseBasicParsing
    if ($Asset.digest -like "sha256:*" -and ("sha256:" + (Get-FileHash $Zip -Algorithm SHA256).Hash) -ne $Asset.digest) {
        throw "Archive checksum mismatch."
    }
    Expand-Archive -LiteralPath $Zip -DestinationPath $Dir
    foreach ($p in $Parts) {
        if (-not (Test-Path -LiteralPath (Join-Path $Dir $p.File) -PathType Leaf)) { throw "Missing $($p.File)" }
    }
    $Source = $Dir
    Write-Host "Got onyxshell $($Release.tag_name)."
} else {
    $Source = $Here
}

# ---------- console address ----------
$IpFile = Join-Path $Here "switch-ip.txt"
if (-not $Ip -and (Test-Path $IpFile)) { $Ip = (Get-Content $IpFile -TotalCount 1).Trim() }
if (-not $Ip) { $Ip = Read-Host "Switch IP address (shown in the FTP app on the console)" }
if (-not $Ip) { throw "No IP address." }
Set-Content -Path $IpFile -Value $Ip -Encoding ascii

# ---------- FTP ----------
function Ftp($method, $path, [byte[]]$data = $null, $renameTo = $null) {
    $r = [Net.FtpWebRequest]::Create("ftp://${Ip}:${Port}$path")
    $r.Method = $method
    $r.Credentials = New-Object Net.NetworkCredential("anonymous", "")
    $r.UseBinary = $true
    $r.UsePassive = $true
    $r.KeepAlive = $false
    $r.Timeout = 20000
    if ($renameTo) { $r.RenameTo = $renameTo }
    if ($data) {
        $r.ContentLength = $data.Length
        $s = $r.GetRequestStream(); $s.Write($data, 0, $data.Length); $s.Close()
    }
    $r.GetResponse().Close()
}
function Exists($path) { try { Ftp ([Net.WebRequestMethods+Ftp]::GetFileSize) $path; $true } catch { $false } }
function Remove($path) { try { Ftp ([Net.WebRequestMethods+Ftp]::DeleteFile) $path } catch {} }
function MakeDirs($path) {
    $acc = ""
    foreach ($seg in ($path.Trim("/").Split("/") | Select-Object -SkipLast 1)) {
        $acc += "/$seg"
        try { Ftp ([Net.WebRequestMethods+Ftp]::MakeDirectory) $acc } catch {}
    }
}
# whole file under a temporary name, then one rename: a broken upload never replaces a working file
function Put($local, $path) {
    MakeDirs $path
    $tmp = "$path.tmp"
    Ftp ([Net.WebRequestMethods+Ftp]::UploadFile) $tmp ([IO.File]::ReadAllBytes($local))
    Remove $path
    Remove "$path.off"
    $name = $path.Substring($path.LastIndexOf("/") + 1)
    try {
        Ftp ([Net.WebRequestMethods+Ftp]::Rename) $tmp $null $name
        return $true
    } catch {
        # the interface is running and keeps its file open: onyxcore swaps in .new at the next start
        Remove "$path.new"
        Ftp ([Net.WebRequestMethods+Ftp]::Rename) $tmp $null "$name.new"
        return $false
    }
}

Write-Host "Connecting to ${Ip}:${Port}..."
try { Ftp ([Net.WebRequestMethods+Ftp]::PrintWorkingDirectory) "/" }
catch { throw "No FTP server at ${Ip}:${Port}. Open the FTP server on the Switch (for example Sphaira with FTP on) and try again." }

foreach ($p in $Parts) {
    $local = Join-Path $Source $p.File
    foreach ($to in $p.To) {
        if (Put $local $to) { Step "$to" } else { Step "$to (as .new, applied at the next start)" }
    }
}
# crash guards start from zero
Ftp ([Net.WebRequestMethods+Ftp]::UploadFile) "/config/onyxshell/boot_guard" ([Text.Encoding]::ASCII.GetBytes("0"))
Ftp ([Net.WebRequestMethods+Ftp]::UploadFile) "/config/onyxshell/ovl_guard" ([Text.Encoding]::ASCII.GetBytes("0"))

Write-Host ""
Write-Host "Done. Restart the Switch to start onyxshell." -ForegroundColor Green
