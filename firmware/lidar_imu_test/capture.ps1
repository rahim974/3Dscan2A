# Enregistre le port serie du ST-LINK (921600 8N1) pendant $Sec secondes
param([string]$Out, [int]$Sec = 30, [string]$Port = 'COM3')
$ErrorActionPreference = 'Stop'
$p = New-Object System.IO.Ports.SerialPort $Port, 921600, 'None', 8, 'One'
$p.ReadBufferSize = 1048576
$p.Open()
$chrono = [Diagnostics.Stopwatch]::StartNew()
$f = New-Object System.IO.StreamWriter((Join-Path (Get-Location) $Out), $false, (New-Object Text.UTF8Encoding $false))
while ($chrono.Elapsed.TotalSeconds -lt $Sec) {
  $s = $p.ReadExisting()
  if ($s) { $f.Write($s); $f.Flush() }
  Start-Sleep -Milliseconds 20
}
$f.Close(); $p.Close()
