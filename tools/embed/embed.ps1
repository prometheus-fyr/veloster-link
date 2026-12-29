# embed.ps1 OUT.c NAME=FILE ... - turns files into C arrays (DWORD NAME[], NAME_len), so cpview carries its DLLs along.
# A missing file becomes an empty array: the program then says at run time that it is not there.
param([string]$out, [Parameter(ValueFromRemainingArguments = $true)][string[]]$items)
$ErrorActionPreference = 'Stop'
$s = New-Object System.Text.StringBuilder
[void]$s.Append("/* made by tools/embed/embed.ps1 - do not edit */`n")
foreach ($i in $items) {
    $n, $f = $i.Split('=', 2)
    $b = if (Test-Path -LiteralPath $f) { [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $f).ProviderPath) } else { New-Object byte[] 0 }
    $p = New-Object byte[] ([Math]::Max(4, ($b.Length + 3) -band -4)); [Array]::Copy($b, $p, $b.Length)
    [void]$s.Append("const unsigned long ${n}_len = $($b.Length)ul;`nconst unsigned long $n[] = {")
    for ($k = 0; $k -lt $p.Length; $k += 4) {
        if ($k % 48 -eq 0) { [void]$s.Append("`n") }
        [void]$s.Append('0x' + [BitConverter]::ToUInt32($p, $k).ToString('X8') + ',')
    }
    [void]$s.Append("`n};`n")
}
[IO.File]::WriteAllText([IO.Path]::Combine((Get-Location).ProviderPath, $out), $s.ToString())
