# Opens the SEGGER RTT console of the Key (STM32) or Comms (nRF52840) through
# OpenOCD and a plain TCP terminal in this window. Type commands, Enter sends.
# Ctrl+C quits (OpenOCD is stopped too).
#
#   knd_rtt.ps1 key            # key_bringup shell / product RTT log
#   knd_rtt.ps1 comms          # comms bring-up counters
#   knd_rtt.ps1 key -Log key_selftest.txt   # also save everything to a file

param(
  [Parameter(Mandatory = $true, Position = 0)][ValidateSet('key', 'comms')][string]$Board,
  [ValidateSet('cmsis-dap', 'stlink', 'jlink')][string]$Probe = 'cmsis-dap',
  [int]$Port = 9090,
  [string]$Log = ''
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'knd_env.ps1') | Out-Null

$target = if ($Board -eq 'key') { 'target/stm32l4x.cfg' } else { 'target/nordic/nrf52.cfg' }
$transport = if ($Probe -ne 'stlink') { '-c "transport select swd"' } else { '' }
# The RTT control block is in RAM; search the first 64 KB (STM32) / 256 KB (nRF).
$ramSize = if ($Board -eq 'key') { '0x10000' } else { '0x40000' }
$ocdArgs = "-f interface/$Probe.cfg $transport -c `"adapter speed 1000`" -f $target -c init " +
        "-c `"rtt setup 0x20000000 $ramSize {SEGGER RTT}`" -c `"rtt start`" -c `"rtt server start $Port 0`""
$ocd = Start-Process -FilePath 'openocd' -ArgumentList $ocdArgs -PassThru -WindowStyle Minimized
Start-Sleep -Seconds 2

try {
  $client = New-Object System.Net.Sockets.TcpClient('127.0.0.1', $Port)
  $stream = $client.GetStream()
  $writer = New-Object System.IO.StreamWriter($stream)
  $writer.AutoFlush = $true
  Write-Host "RTT console for $Board on port $Port. Type 'help' + Enter. Ctrl+C quits." -ForegroundColor Cyan
  $line = ''
  while ($client.Connected) {
    while ($stream.DataAvailable) {
      # Not through a StreamReader: it holds back what it has read ahead, so the last lines never show.
      $b = $stream.ReadByte()
      if ($b -lt 0) { break }  # closed
      $c = [char]$b
      Write-Host -NoNewline $c
      if ($Log) { Add-Content -Path $Log -Value $c -NoNewline }
    }
    if ([Console]::KeyAvailable) {
      $k = [Console]::ReadKey($true)
      if ($k.Key -eq 'Enter') { $writer.Write("$line`n"); Write-Host ''; $line = '' }
      elseif ($k.Key -eq 'Backspace') { if ($line.Length) { $line = $line.Substring(0, $line.Length - 1); Write-Host -NoNewline "`b `b" } }
      else { $line += $k.KeyChar; Write-Host -NoNewline $k.KeyChar }
    }
    Start-Sleep -Milliseconds 10
  }
} finally {
  if ($client) { $client.Close() }
  if ($ocd -and -not $ocd.HasExited) { Stop-Process -Id $ocd.Id -Force }
}
