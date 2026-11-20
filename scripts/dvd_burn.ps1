# dvd_burn.ps1 -GameRoot DIR [-Games "A","B",...] [-Folder "PSX Games"] [-Appendable] [-DryRun]
# dvd_burn.ps1 -Iso FILE.iso [-Appendable] [-DryRun]     (a finished image from scripts/dvd_iso.py)
#
# Burns PS1 games to a blank DVD for WiiStation's Load from DVD, with Windows' own burning
# engine (IMAPI2): one session, ISO9660 + Joliet, finalized.
#
# Do NOT burn with Explorer's "Like a USB flash drive" option: that writes a Live File System
# (UDF, open session) that WiiStation cannot read. Use this script, or Explorer's
# "With a CD/DVD player" option and then "Finish burning".
#
# Two layouts:
#  - With -Games: each named game FOLDER of GameRoot goes to <Folder>/<game>/ (the layout the
#    tests/dvd chains use: dvd:/PSX Games/<game>), with its subfolders.
#  - Without -Games: every FILE in GameRoot (e.g. a folder of .chd files) goes to the disc root.
#
# -Iso burns an image as it is: IMAPI2FS cannot author a file over 2 GiB, dvd_iso.py can. The image
#  has Dolphin's GameCube header in its system area (bytes 0-0x43F); a Wii ignores it.
# The disc is finalized (closed) by default: the most compatible, and nothing can be added later.
# -Appendable leaves it open instead; WiiStation reads the first session only, so games added in
#  a later burn do not appear on the Wii. (-Finalize is accepted for old command lines.)
# -DryRun checks the media and the sizes and writes nothing. Run it first.
#
# A Wii reads DVD-R and, on some drives, DVD+R; no Wii reads CDs. Many Wiis made after 2008
# cannot read burned DVDs at all (src/wii/fileBrowser/fileBrowser-DVD.c).
param(
    [string]$GameRoot,
    [string[]]$Games,
    [string]$Iso,
    [string]$Folder = 'PSX Games',
    [string]$VolumeName = 'WIISTATION_PS1',
    [switch]$Appendable,
    [switch]$Finalize,
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
$close = -not $Appendable
. (Join-Path $PSScriptRoot 'dvd_tree.ps1')
if (-not $Iso -and -not $GameRoot) { throw 'give -Iso FILE, or -GameRoot DIR [-Games ...]' }

$dm = New-Object -ComObject IMAPI2.MsftDiscMaster2
if ($dm.Count -lt 1) { throw 'no disc burner' }
$rec = New-Object -ComObject IMAPI2.MsftDiscRecorder2
$rec.InitializeDiscRecorder($dm.Item(0))
$fmt = New-Object -ComObject IMAPI2.MsftDiscFormat2Data
$fmt.Recorder = $rec
$fmt.ClientName = 'WiiStation dvd_burn.ps1'
if (-not $fmt.IsCurrentMediaSupported($rec)) { throw 'the disc in the burner cannot take data' }
$names = @{6='DVD+R';7='DVD+RW';9='DVD-R';10='DVD-RW';8='DVD+R DL';11='DVD-R DL'}
$media = $names[[int]$fmt.CurrentPhysicalMediaType]
if (-not $media) { throw "not a DVD (media type $($fmt.CurrentPhysicalMediaType)): a Wii cannot read CDs" }
if (-not ($fmt.CurrentMediaStatus -band 2)) { throw "the $media is not blank" }
$free = [int64]$fmt.FreeSectorsOnMedia * 2048

if ($Iso) {
    if (-not (Test-Path -LiteralPath $Iso -PathType Leaf)) { throw "no image: $Iso" }
    $imageStream = [WsxFileStream]::Open((Resolve-Path -LiteralPath $Iso).Path)
    $need = (Get-Item -LiteralPath $Iso).Length
    "{0}: image {1:N0} bytes, free {2:N0} ({3:N0} spare); finalize: {4}" -f $media, $need, $free, ($free - $need), $close
} else {
    $fs = New-Object -ComObject IMAPI2FS.MsftFileSystemImage
    $fs.ChooseImageDefaults($rec)
    $fs.FileSystemsToCreate = 3          # ISO9660 | Joliet: what WiiStation's libiso9660 reads
    $fs.VolumeName = $VolumeName
    $bytes = [int64]0
    if (-not $Games) {
        $files = @(Get-ChildItem -LiteralPath $GameRoot -File)
        if (-not $files) { throw "no files in $GameRoot" }
        foreach ($f in $files) { $bytes += $f.Length; $fs.Root.AddFile($f.Name, [WsxFileStream]::Open($f.FullName)) }
        $Games = $files.Name
    } else {
        $fs.Root.AddDirectory($Folder)
        $top = $fs.Root.Item($Folder)
        foreach ($g in $Games) {             # a name may hold a subfolder: "Formats/Frogger (USA) [CBN]";
            $src = Join-Path $GameRoot $g     # a full path (another folder) goes in under its own name
            $rel = $g
            if ([IO.Path]::IsPathRooted($g)) { $src = $g; $rel = Split-Path -Leaf $g }
            if (-not (Test-Path -LiteralPath $src)) { throw "no folder: $src" }
            $d = $top
            foreach ($part in $rel -split '[\\/]') {
                try { $d = $d.Item($part) } catch { $d.AddDirectory($part); $d = $d.Item($part) }
            }
            $bytes += Add-DvdTree $d $src
        }
    }
    $image = $fs.CreateResultImage()
    $need = [int64]$image.TotalBlocks * 2048
    "{0}: {1} games, {2:N0} bytes of files, image {3:N0} bytes, free {4:N0} ({5:N0} spare); finalize: {6}" -f `
        $media, $Games.Count, $bytes, $need, $free, ($free - $need), $close
    $imageStream = $image.ImageStream
}
if ($need -gt $free) { throw 'the games do not fit' }
if ($DryRun) { 'dry run: nothing written'; return }

$fmt.ForceMediaToBeClosed = $close
$t0 = Get-Date
"burning to $($rec.VolumePathNames -join ',') ..."
$fmt.Write($imageStream)
"done in {0:N0} s" -f ((Get-Date) - $t0).TotalSeconds
