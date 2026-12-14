# Finds code reached only through computed jumps (JP (HL), RET to a pushed address...).
#   .\find_entries.ps1 <game> [-Frames 1500]
# Builds and runs <game>-test.exe headless; each "No translated code at $XXXX" adds XXXX to
# entry_points in games\<game>\game.toml (the line must exist: entry_points = [...]) and
# rebuilds, until the test run reaches -Frames frames. Without -Play no keys are pressed
# (menu and attract mode); with -Play it plays with verify.py's random keys (game.toml
# [verify]), e.g. -Play -Frames 30000 to reach game over. Code that random keys never reach
# shows up while playing: the window names the address to add. -Cheats turns on every [[cheat]]
# of the game (infinite lives, immunity...), so random keys live longer and get further.
# -CheatList 0,3: only those cheats (counted from 0), when others break the game (leaving a Dizzy's map).
# -ExeArgs adds arguments for the test exe (--music,ay). -KeysFile plays a test exe's --input file instead (private/scripts/keys_input.py: menus random keys miss).
param([Parameter(Mandatory)][string]$Game, [int]$Frames = 1500, [int]$Max = 100, [switch]$Play, [int]$Seed = 1,
      [switch]$Cheats, [int[]]$CheatList, [string]$KeysFile, [string[]]$ExeArgs)
$root = $PSScriptRoot
$toml = "$root\games\$Game\game.toml"
if (-not (Select-String -Path $toml -Pattern '^entry_points = \[' -Quiet)) { throw "add a line 'entry_points = []' to $toml" }
$keys = @()
if ($Play) {
    $kb = "$root\build\$Game\play-keys.bin"
    New-Item -ItemType Directory -Force (Split-Path $kb) | Out-Null
    python -P -c "import sys, tomllib; sys.path.insert(0, sys.argv[1]); from verify import key_script; v = tomllib.load(open(sys.argv[2], 'rb')).get('verify', {}); open(sys.argv[3], 'wb').write(b''.join(key_script(int(sys.argv[4]), int(sys.argv[5]), v.get('start', '5'), v.get('avoid', '').split())))" $root $toml $kb $Frames $Seed
    $keys = '--input', $kb
}
if ($KeysFile) { $keys = '--input', (Resolve-Path $KeysFile).Path }
if ($Cheats) {
    $n = (Select-String -Path $toml -Pattern '^\[\[cheat\]\]').Count
    foreach ($c in 0..($n - 1)) { $keys += '--cheat', $c }
}
foreach ($c in $CheatList) { $keys += '--cheat', $c }
$keys += $ExeArgs   # -ExeArgs --music,ay: the Dizzy games' 128K branches and their bank
for ($i = 0; $i -lt $Max; $i++) {
    & "$root\build.ps1" $Game -TestOnly *> $null
    if ($LASTEXITCODE) { & "$root\build.ps1" $Game -TestOnly 2>&1 | Select-Object -Last 15; throw 'build failed' }
    $err = & "$root\build\$Game\$Game-test.exe" --test $Frames @keys 2>&1 |
        Where-Object { $_ -is [System.Management.Automation.ErrorRecord] } | ForEach-Object { "$_" }
    $m = [regex]::Match(($err -join "`n"), 'No translated code at \$([0-9A-F]{4})( in overlay (\d+)| in the bank)?')
    if (-not $m.Success) {
        if ($err) { Write-Host "stopped: $($err -join ' ')" } else { Write-Host "ran $Frames frames" }
        return
    }
    $a = $m.Groups[1].Value
    $key, $v = 'entry_points', "0x$a"
    if ($m.Groups[3].Success) { $key, $v = 'overlay_entries', "0x$($m.Groups[3].Value)$a" }   # the version << 16 | the address
    elseif ($m.Groups[2].Success) { $key = 'entries' }   # [bank]'s
    Write-Host "adding `$$a$(if ($m.Groups[3].Success) { " (overlay $($m.Groups[3].Value))" })"
    $text = Get-Content $toml -Raw
    if ($text -notmatch "(?m)^$key = \[") { throw "add a line '$key = []' to $toml" }
    if ($text -match "(?m)^$key = \[\s*\]") { $text = $text -replace "(?m)^$key = \[\s*\]", "$key = [$v]" }
    else { $text = $text -replace "(?m)^$key = \[([^\]]*?),?(\s*)\]", "$key = [`$1, $v`$2]" }   # a list over several lines may end in a comma
    Set-Content $toml $text -NoNewline
}
Write-Host "gave up after $Max additions"
