# zxrecomp pipeline: games\<name>\game.toml -> build\<name>\<name>.exe
#   .\build.ps1 jetpac           -> <name>.exe (game) and <name>-test.exe (headless, for verify.py)
#   .\build.ps1 jetpac -Trace    -> also <name>-trace.exe (per-instruction trace, slow)
#   .\build.ps1 jetpac -TestOnly -> only <name>-test.exe (works while the game is running)
#   .\build.ps1 jetpac -Tcc      -> compile with third_party\tcc (TinyCC) instead of Visual Studio,
#                                   as the launcher does on players' PCs (no icon resource)
#   .\build.ps1 jetpac -Tape x.z80   -> from this tape or snapshot instead of game.toml's
#   .\build.ps1 cookie -TestOnly -Rom128 -> build\<name>-128: the 128K's 48 BASIC ROM in place of the 48K's, to replay
#                                   a recording made on a 128K (private/scripts/rzx_replay.py; not for players)
#   .\build.ps1 jetsetwilly -TestOnly -NoFix -> build\<name>-nofix: without game.toml's fix (the disassembly's bug
#                                   fixes), to replay recordings of the original game (not for players)
param([Parameter(Mandatory)][string]$Game, [switch]$Trace, [switch]$TestOnly, [switch]$Tcc, [string]$Tape, [switch]$Rom128, [switch]$NoFix)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$out = Join-Path $root "build\$Game"
$env:ZXRECOMP_ROM = ''
if ($Rom128) { $out += '-128'; $env:ZXRECOMP_ROM = '128-1.rom' }
$env:ZXRECOMP_NOFIX = ''
if ($NoFix) { $out += '-nofix'; $env:ZXRECOMP_NOFIX = '1' }

$tapeArg = @()
if ($Tape) { $tapeArg += (Resolve-Path $Tape).Path }
python -P (Join-Path $root 'recomp.py') (Join-Path $root "games\$Game\game.toml") $out @tapeArg
if ($LASTEXITCODE) { exit $LASTEXITCODE }

if ($Tcc) {
    $tccExe = "$root\third_party\tcc\tcc.exe"
    $defs = New-Item -ItemType Directory -Force "$out\tcc-lib"
    foreach ($dll in 'opengl32', 'user32') {   # import libraries from this PC's system DLLs (SDL3.dll: loaded at run time)
        & $tccExe -impdef "$env:SystemRoot\System32\$dll.dll" -o "$defs\$dll.def"
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    }
    $src = @("-I$root", "-I$root\third_party\SDL3\include", "$out\game.c", "$root\spectrum.c", "$root\video.c", "-L$defs", '-lopengl32', '-luser32', '-lgdi32')
    if (-not $TestOnly) { & $tccExe @src '-Wl,-subsystem=windows' -o "$out\$Game.exe"; if ($LASTEXITCODE) { exit $LASTEXITCODE } }
    & $tccExe @src -o "$out\$Game-test.exe"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
} else {
    $installer = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
    $env:PATH = "$installer;$env:PATH"   # vcvars64.bat runs vswhere.exe itself
    $vs = & "$installer\vswhere.exe" -latest -products * -property installationPath
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $libs = 'user32.lib gdi32.lib opengl32.lib'
    # generated code unoptimized: /O2 takes minutes on one giant function, /Od takes seconds
    # and still runs a 48K game ~60x faster than real time
    $runtime = 'spectrum.obj video.obj'
    $cl = ''
    if (Test-Path "$out\game.rc") {   # recomp.py writes it when game.toml has an [icon]
        $cl = 'rc /nologo /fo game.res game.rc && '
        $runtime += ' game.res'
    }
    $cl += "cl /nologo /Od /W3 /I`"$root`" /c game.c" +
          " && cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /I`"$root\third_party\SDL3\include`" /c `"$root\spectrum.c`" `"$root\video.c`""
    if (-not $TestOnly) { $cl += " && link /nologo game.obj $runtime $libs /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /OUT:$Game.exe" }
    $cl += " && link /nologo game.obj $runtime $libs /SUBSYSTEM:CONSOLE /OUT:$Game-test.exe"
    if ($Trace) {
        $cl += " && cl /nologo /Od /DTRACE /I`"$root`" /c game.c /Fo:game_trace.obj" +
               " && link /nologo game_trace.obj $runtime $libs /SUBSYSTEM:CONSOLE /OUT:$Game-trace.exe"
    }
    cmd /c "`"$vcvars`" >nul && cd /d `"$out`" && $cl 2>&1"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
if ($TestOnly) { Write-Host "Built $out\$Game-test.exe"; exit 0 }
# shaders, SDL3.dll and librashader.dll (for .slangp presets) next to the exe, replacing the old set
if (Test-Path "$out\shaders") { Remove-Item "$out\shaders" -Recurse -Force }
Copy-Item "$root\shaders" "$out\shaders" -Recurse
$dll = "$root\third_party\librashader\librashader.dll"
if ((Test-Path $dll) -and -not (Test-Path "$out\librashader.dll")) { Copy-Item $dll $out }
$sdl = "$root\third_party\SDL3\SDL3.dll"
if (-not (Test-Path "$out\SDL3.dll") -or (Get-FileHash $sdl).Hash -ne (Get-FileHash "$out\SDL3.dll").Hash) { Copy-Item $sdl $out }
Write-Host "Built $out\$Game.exe"
