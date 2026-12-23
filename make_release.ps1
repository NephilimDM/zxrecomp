# Builds the launcher release: release\ZX Recomp\ (folder) and release\ZXRecomp-<version>.zip
#   .\make_release.ps1 [-Version v0.3.0]
# The folder holds ZX Recomp.exe (the Qt Quick launcher, launcher_qml\main.py, with the Tk launcher's logic behind
# it + recomp.py + Python + PySide6 + SkoolKit, PyInstaller, one file: the recipes, the runtime sources, TinyCC,
# the shaders, SDL3.dll, librashader.dll and zxvideo.dll inside it, never seen), the readme and the licences (the
# Tk launcher, launcher.py, is no longer in the release: the user's choice); the readme links the
# sources of SkoolKit and TinyCC (no sources folder,
# the user's choice; zxrecomp's own: a link once it is on GitHub). No byte of any game: players
# build each exe from their own tape.
param([string]$Version = 'v0.3.0')
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
if (-not (Select-String -Path "$root\launcher.py" -SimpleMatch "VERSION = '$($Version.TrimStart('v'))'")) { throw "launcher.py's VERSION (its About page) is not $Version" }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
function New-Zip($dir, $zip, $withFolder, $only) {   # entry names with '/': PowerShell 5.1's zip tools write '\'
    # $only: the names in $dir to take (none: all)
    if (Test-Path $zip) { Remove-Item $zip }
    $base = if ($withFolder) { Split-Path $dir -Parent } else { $dir }
    $fs = [IO.File]::Open($zip, [IO.FileMode]::Create)
    $za = New-Object IO.Compression.ZipArchive($fs, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($f in Get-ChildItem $dir -Recurse -File) {
            if ($only -and $only -notcontains $f.FullName.Substring($dir.Length + 1).Split('\')[0]) { continue }
            $name = $f.FullName.Substring($base.Length + 1).Replace('\', '/')
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($za, $f.FullName, $name, [IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally { $za.Dispose(); $fs.Dispose() }
}
$rel = "$root\release\ZX Recomp"
# only what this script makes there is made anew (and zipped): the launcher's own files, when it is
# tried from this folder (settings.json, the downloaded screens, Games), stay
$made = 'ZX Recomp.exe', 'README.txt', 'LICENSE.txt', 'licences', 'recomplauncher.json'
foreach ($m in $made + 'ZX Recomp Big Picture.bat') { if (Test-Path "$rel\$m") { Remove-Item "$rel\$m" -Recurse -Force } }   # the bat: the Tk launcher's
New-Item -ItemType Directory -Force $rel | Out-Null

# every recipe made again from its game.toml first, so none ships out of date: the key game in
# recipes\<name>\recipe[-<edition>].toml names its games\<game> (make_recipe.py <game> <name> [edition])
foreach ($r in Get-ChildItem "$root\recipes" -Recurse -Filter 'recipe*.toml') {
    $game = [regex]::Match((Get-Content $r.FullName -Raw), '(?m)^game = "([^"]+)"').Groups[1].Value
    if (-not $game) { throw "$($r.FullName): no game = `"...`" naming its games\<game>" }
    $recipeArgs = @($game, $r.Directory.Name)
    if ($r.BaseName -match '^recipe-(.+)$') { $recipeArgs += $Matches[1] }
    python -P "$root\make_recipe.py" @recipeArgs
    if ($LASTEXITCODE) { throw "recipe for $game failed" }
}

# what the launcher needs, laid out as in its folder, goes inside the exe (launcher.py find: DATA)
$bundle = "$root\release\bundle"
if (Test-Path $bundle) { Remove-Item $bundle -Recurse -Force }
New-Item -ItemType Directory -Force "$bundle\runtime\third_party\librashader" | Out-Null
New-Item -ItemType Directory -Force "$bundle\runtime\third_party\SDL3" | Out-Null
# the recipes' own files only: a build's leftovers in a recipe's folder (the game's memory, tape snapshots, its
# translated code: recipes\backtoskool had them, 2026-12-03) must never ship
foreach ($f in Get-ChildItem "$root\recipes" -Recurse -File -Include 'recipe*.toml', 'code*.txt', 'known.txt', '*.zxbg') {
    $to = Join-Path "$bundle\recipes" $f.FullName.Substring("$root\recipes".Length + 1)
    New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
    Copy-Item $f.FullName $to
}
$other = Get-ChildItem "$root\recipes" -Recurse -File -Exclude 'recipe*.toml', 'code*.txt', 'known.txt', '*.zxbg'
if ($other) { Write-Warning "left out of the release, not a recipe's file: $($other.FullName -join ', ')" }
# the recipes as a Python package (zxrecipes): in the exe's Python archive, read from there, never unpacked to disk
python -P "$root\bundle_recipes.py" "$bundle\recipes" "$bundle\py"
if ($LASTEXITCODE) { throw 'bundle_recipes.py failed' }
$recipeMods = (Get-ChildItem "$bundle\py\zxrecipes\bg*.py" | ForEach-Object { "--hidden-import zxrecipes.$($_.BaseName)" }) -join ' '
Copy-Item "$root\spectrum.c", "$root\video.c", "$root\video.h", "$root\z80.h", "$root\plat.h", "$root\winx.h", "$root\gl11.h", "$root\sdlx.h" "$bundle\runtime"
Copy-Item "$root\third_party\librashader\librashader.h" "$bundle\runtime\third_party\librashader"
Copy-Item "$root\third_party\SDL3\include" "$bundle\runtime\third_party\SDL3\include" -Recurse   # its headers: the games' build
Copy-Item "$root\third_party\tcc" "$bundle\tcc" -Recurse
Remove-Item "$bundle\tcc\examples" -Recurse -Force
Copy-Item "$root\shaders" "$bundle\shaders" -Recurse
Copy-Item "$root\third_party\librashader\librashader.dll" $bundle
Copy-Item "$root\third_party\SDL3\SDL3.dll" $bundle   # the games' (one copy in the games folder) and the launcher's controller

$pyi = "$root\release\pyinstaller"
New-Item -ItemType Directory -Force $pyi | Out-Null
$data = ('runtime', 'tcc', 'shaders' | ForEach-Object { "--add-data `"$bundle\$_;$_`"" }) -join ' '   # (recipes: zxrecipes)
$data += " --add-data `"$bundle\librashader.dll;.`" --add-data `"$bundle\SDL3.dll;.`""
$data += " --add-binary `"$root\zxvideo.dll;.`""   # the gamelist videos' player (zxvideo/, FFmpeg in it)
$data += " --add-data `"$root\launcher_qml\Main.qml;.`""   # the window (main.py loads it from beside itself)
$data += " --add-data `"$root\launcher_qml\music.m4a;.`""   # the menu's music (zxvideo plays it: backend.update_music)
# shown at once while the exe unpacks itself (5 s), closed by main.py at the window's first frame (made by
# art\splash_launcher.py, in the folder above the project: a Spectrum loading a tape)
$data += " --splash `"$root\launcher_qml\splash.png`""
$data += " --add-data `"$root\launcher.ico;.`" --icon `"$root\launcher.ico`""   # the window's icon and the exe's
# Pillow for the pictures (backend.py, engine.py): not its AVIF, WebP, fonts and colour profiles (6 MB
# more), nor numpy, which PyInstaller takes along with it (13 MB more)
$data += ' ' + (('PIL._avif', 'PIL._webp', 'PIL._imagingft', 'PIL._imagingcms', 'numpy' | ForEach-Object { "--exclude-module $_" }) -join ' ')
# PySide6 is only in third_party\python (PyInstaller's hooks import it: PYTHONPATH as well as --paths)
$env:PYTHONPATH = "$root\third_party\python"
# the spec from these options, then slim_release.py takes out of it what the launcher never uses (Qt's styles, other
# QML modules, translations, software OpenGL...: the exe unpacks everything at each start, less is a quicker one)
# through cmd: PyInstaller logs to stderr, which PowerShell 5.1 would turn into errors
cmd /c "python -m PyInstaller.utils.cliutils.makespec --onefile --windowed --name `"ZX Recomp`" --specpath `"$pyi\work`" --paths `"$root`" --paths `"$root\launcher_qml`" --paths `"$root\third_party\python`" --paths `"$bundle\py`" --hidden-import zxrecipes $recipeMods --hidden-import recomp --hidden-import launcher --hidden-import zxvideo --hidden-import backend --hidden-import engine --hidden-import draw --hidden-import pad --hidden-import jobs --hidden-import walker --hidden-import prepare --collect-all skoolkit $data `"$root\launcher_qml\main.py`" > `"$pyi\log.txt`" 2>&1"
$built = $LASTEXITCODE
if (-not $built) {
    python -P "$root\slim_release.py" "$pyi\work\ZX Recomp.spec"
    cmd /c "python -m PyInstaller --noconfirm --clean --distpath `"$pyi`" --workpath `"$pyi\work`" `"$pyi\work\ZX Recomp.spec`" >> `"$pyi\log.txt`" 2>&1"
    $built = $LASTEXITCODE
}
Remove-Item Env:PYTHONPATH
if ($built) { Get-Content "$pyi\log.txt" -Tail 20; exit $built }
Copy-Item "$root\release\pyinstaller\ZX Recomp.exe" $rel
Remove-Item $bundle -Recurse -Force

$lic = New-Item -ItemType Directory -Force "$rel\licences"
$skool = Get-ChildItem (python -P -c "import skoolkit, os; print(os.path.dirname(os.path.dirname(skoolkit.__file__)))") -Directory -Filter 'skoolkit-*.dist-info' | Select-Object -First 1
Copy-Item "$($skool.FullName)\licenses\COPYING" "$lic\SkoolKit-GPL-3.0.txt"
Copy-Item (Join-Path (python -P -c "import sys, os; print(os.path.dirname(sys.executable))") 'LICENSE.txt') "$lic\Python-PSF.txt"
$pil = Get-ChildItem (python -P -c "import PIL, os; print(os.path.dirname(os.path.dirname(PIL.__file__)))") -Directory -Filter 'pillow-*.dist-info' | Select-Object -First 1
Copy-Item "$($pil.FullName)\licenses\LICENSE" "$lic\Pillow-MIT-CMU.txt"   # with the licences of the libraries in it
Copy-Item "$root\third_party\librashader\README.txt" "$lic\librashader.txt"
Copy-Item "$root\third_party\librashader\LICENSE-MPL-2.0.txt" "$lic\librashader-MPL-2.0.txt"
Copy-Item "$root\third_party\tcc\COPYING" "$lic\TinyCC-LGPL-2.1.txt"
Copy-Item "$root\third_party\SDL3\README.txt" "$lic\SDL3.txt"
Copy-Item "$root\third_party\SDL3\LICENSE.txt" "$lic\SDL3-zlib.txt"
Copy-Item "$root\third_party\ffmpeg\COPYING.LGPLv2.1" "$lic\FFmpeg-LGPL-2.1.txt"
Copy-Item "$root\third_party\ffmpeg\README.txt" "$lic\FFmpeg.txt"
Copy-Item "$root\third_party\qt\README.txt" "$lic\Qt-PySide6.txt"
if (Test-Path "$root\third_party\qt\LGPL-3.0.txt") { Copy-Item "$root\third_party\qt\LGPL-3.0.txt" "$lic\Qt-PySide6-LGPL-3.0.txt" }
else { Write-Warning "third_party\qt\LGPL-3.0.txt missing: Qt's licence text is not in the release" }
Copy-Item "$root\LICENSE" "$rel\LICENSE.txt"
Copy-Item "$root\release-readme.txt" "$rel\README.txt"
# Recomp Launcher (recomplauncher.com) reads it next to the exe: the games folder as its input, --prepare builds the
# games, ZXRECOMP_DATA its data folder (launcher_qml\prepare.py)
Copy-Item "$root\recomplauncher.json" "$rel\recomplauncher.json"

$zip = "$root\release\ZXRecomp-$Version.zip"
New-Zip $rel $zip $true $made
Write-Host "Release: $rel"
Write-Host "Zip: $zip ($([int]((Get-Item $zip).Length / 1MB)) MB)"
