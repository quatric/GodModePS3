# GodModePS3

A text-mode file manager for the **PlayStation 3**, in the style of [GodMode9](https://github.com/d0k3/GodMode9). It is
the PS3 port of [GodModeWii](https://github.com/quatric/GodModeWii) and [GodModeU](https://github.com/quatric/GodModeU):
a text grid on the TV, a cursor, and every drive the console can reach, with save, disc and package tools of its own.

By quatric & cmyksoda.

> [!WARNING]
> **This is an early version that has hardly been run on a real PS3 yet.** It runs in the RPCS3 emulator, where browsing,
> copying, the viewers, save backups, package queueing and the FTP server were tried. See [Not yet
> tested](#not-yet-tested). Back up anything you care about before you point it at it.

> [!CAUTION]
> **Writing to the system flash can permanently brick your console.** Those drives are locked by default and copying
> *from* them is always safe. Changing one asks for the **Konami code** (Up, Up, Down, Down, Left, Right, Left, Right,
> Circle, Cross), and files the console needs to start are refused even then. There is no warranty: what you do with it
> is your responsibility.

## Screenshots

<table>
  <tr>
    <td><img src="docs/screenshots/drives.png" alt="Choosing a drive" width="100%"><br><sub>Choosing a drive</sub></td>
    <td><img src="docs/screenshots/browser.png" alt="Browsing the hard disk" width="100%"><br><sub>Browsing the hard disk</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/actions.png" alt="File actions" width="100%"><br><sub>File actions</sub></td>
    <td><img src="docs/screenshots/system-menu.png" alt="System menu" width="100%"><br><sub>System menu</sub></td>
  </tr>
</table>

## Install

It needs a PS3 that runs homebrew: custom firmware or PS3HEN. Copy `GodModePS3.pkg` to a USB drive and install it from the
XMB's *Package Manager*. Settings, themes, screenshots and dumps' logs are kept in `/dev_hdd0/GodModePS3/`.

## Drives

| Drive | Path | Notes |
| --- | --- | --- |
| Hard disk | `hdd0:/` | Games, saves, users |
| USB drives | `usb1:/` to `usb8:/` | FAT32 through the system. exFAT (read and write) and NTFS (read-only) through GodModePS3's own code; ext2/3/4, HFS+, APFS, XFS and ZFS open read-only |
| Card slots | `sd:/`, `ms:/`, `cf:/` | On models that have them |
| Disc | `disc:/` | The disc in the Blu-ray drive, or a mounted disc image. Read-only |
| Hard disk cache | `hdd1:/` | When it is mounted |
| System flash | `flash:/`, `flash2:/`, `flash3:/` | Protected |
| System flash, writable | `blind:/` | Mounted when you ask for it. Protected, needs custom firmware |

## Controls

| Button | In the file browser |
| --- | --- |
| **Cross** | Open a folder, archive or file. Paste on the green `Paste` row |
| **Circle** | Up one folder |
| **Square** | Mark / unmark the item and move down |
| **Triangle** | Actions menu |
| **R1** / **L1** | Copy / cut the marked items |
| D-Pad | Move, page up / down |
| **START** | HOME menu |
| **Square + Triangle** | Screenshot, into `GodModePS3/screenshots/` |

Consoles that confirm with Circle have Cross and Circle the other way round. Keyboards, mice and the BD remote work too;
see [libps3input](https://github.com/quatric/libps3input).

## PS3 features

* **Dump the disc in the drive** to the hard disk or USB: a game's files, laid out as backup managers keep them, or an
  image of the disc's sectors with its MD5. The image needs custom firmware or HEN, and a PS3 game's sectors stay encrypted
  with the disc's own key.
* **Disc images** (PS3, PS1, DVD, Blu-ray `.iso`) mount as the disc in the drive on firmware with Cobra, and open as
  folders on any.
* **Save data:** back up to USB in the layout the XMB reads (`PS3/SAVEDATA`), restore for any user, and resign for this
  console, user and account.
* **Packages:** see what a `.pkg` holds, and hand it to the XMB to install. A program can't install a package itself, so
  it is queued as an *Install* bubble or put where the Package Manager lists it.
* **USB drives** show up by themselves when they are plugged in. *Console > USB drives* says what the console sees on each
  port, and *Tools* can format a drive the PS3 can't read as FAT32. Games, saves to restore and packages have to be on a
  drive the system itself reads.
* **Redump:** a clean disc image, or one that is on a drive already, can be checked against Redump's lists.
* **Quick actions** dump a disc with settings chosen once. **Covers** come from GameTDB, by the game's ID.
* **Launch** games and apps from the hard disk, and keep favourites in the HOME menu.
* `PARAM.SFO` viewer, console information, temperatures, soft restart, reboot and power off. The console's IDs (IDPS, PSID)
  are never shown or sent.

## Everything else

* Copy, cut, paste, delete, rename, find, zip, compare, and text and hex editors, with multi-select and free space bars
* Archives (zip, 7z, RAR and many game formats) and ISO 9660 / UDF images open like folders
* Viewers for images, audio, MIDI, video, text, PDF, EPUB, Miis and the Wii and Wii U formats GodModeU reads
  ([docs/FORMATS.md](docs/FORMATS.md)), chosen from what is inside the file
* **Super Audio CD images** (`.iso`) open like folders: the stereo and multichannel tracks as `.dff` files with their
  titles, and the album's texts. DSD music (`.dsf`, `.dff`, plain or DST-packed) plays, turned into PCM, two channels at a
  time. Unpacking DST is a lot of work for the PS3: if a multichannel track stutters, copy it out of the image first, which
  unpacks it. SACD discs themselves can't be read: that takes an early PS3 with an SACD drive and keys that can't be included
* Audio visualizers, with MilkDrop through [projectM](https://github.com/projectM-visualizer/projectm)
* **FTP server**, read / write or read-only, and one that unpacks the archives sent to it
* **Wiiload / ps3load** receiver: archives with `USRDIR/EBOOT.BIN` in them go into `game/`, packages into `packages/`, and
  a `.self` is offered to start
* **IR remote**, through a network IR blaster, since the PS3 has no infrared LED. See
  [libps3ir](https://github.com/quatric/libps3ir); its `irdb.dat` goes in `/dev_hdd0/GodModePS3/`
* Sketchpad (with the DualShock 3's pressure, USB pen tablets and the uDraw GameTablet), alarm clock, calculator, calendar,
  screensaver and colour themes
* Screen, memory, controller and safe zone tests
* Search in the text and hex viewers

### FTP

There is no login: any user name and password is accepted, so use it on a network you trust. Connections from outside
private address ranges are refused, protected drives still need the code entered on the console, and uploads only replace a
file when they are complete.

## Not yet tested

Nothing here has been tried on a console, and RPCS3 can't stand in for one in these parts:

* installing a queued package from the XMB, mounting images through Cobra, and dumping real discs
* whether a game accepts a resigned save. The code is Apollo's, but the save tests here use made-up files, so keep your
  original
* the raw storage, system flash, temperature and power calls
* sound, video and MilkDrop speed
* exFAT and NTFS USB drives and formatting: tried with disk images in RPCS3 and checked on a computer, not with a real
  drive. HEN may refuse the raw access they need
* pen tablets, the uDraw GameTablet and the power light

Reports from real hardware are very welcome.

## What GodModeWii and GodModeU have that this doesn't

NAND, MLC and SLC access, installing WADs, WUPs, IOSes and Wii Menu themes, memory cards, BootMii and burning DVDs need a
Nintendo console. Audio CDs, voice memos and writing to NTFS haven't been ported. The 3D model viewer and animated Wii
banners (both drawn with the Wii's GX) are left out.

## Building

Install [ps3toolchain](https://github.com/ps3dev/ps3toolchain) with PSL1GHT and ps3libraries, and set `PS3DEV`.

```sh
git clone --recursive https://github.com/quatric/GodModePS3
cd GodModePS3
make          # GodModePS3.pkg
make self     # GodModePS3.self, for ps3load or RPCS3
make test     # the parts that don't need a console, on the computer
```

## License

GodModePS3 is released under the **GNU General Public License v3.0 or later** (see `LICENSE`). libps3input and libps3update
are AGPL-3.0, libps3ir is Apache-2.0, unarr is LGPL-3.0 and projectM (`libpmsoft/projectm`, changes listed in
`libpmsoft/CHANGES.md`) is LGPL-2.1-or-later. NTFS-3G (`libextfs/ntfs`) is
GPL-2.0-or-later and FatFs (`libextfs/fatfs`) has its own BSD-style licence. libwebp (`libwebp`) is
BSD-3-Clause, with a patent grant (`libwebp/PATENTS`). The MilkDrop presets keep their authors' names;
`libpmsoft/presets/README.md` says where they come from.

GodModePS3 has nothing to do with Sony Interactive Entertainment.

## Credits

It stands on a lot of other people's work. Thank you!

**PS3 code**

* [Apollo Save Tool](https://github.com/bucanero/apollo-ps3) (Bucanero, GPL-3.0): the `PARAM.PFD` code (`source/pfd/`),
  which is flatz's pfd tool, and how a save is signed for another console
* [IRISMAN](https://github.com/aldostools/IRISMAN) (aldostools, Estwald, D_Skywalk; GPL-3.0): the XMB install queue's
  files, Cobra's disc image calls and the raw storage calls
* [webMAN MOD](https://github.com/aldostools/webMAN-MOD) (aldostools, deank; GPL-3.0): mounting the system flash for
  writing
* [PSL1GHT](https://github.com/ps3dev/PSL1GHT), [ps3toolchain](https://github.com/ps3dev/ps3toolchain) and ps3libraries
  (ps3dev): the SDK, the toolchain and the libraries
* [libps3input](https://github.com/quatric/libps3input), [libps3update](https://github.com/quatric/libps3update) and
  [libps3ir](https://github.com/quatric/libps3ir) (quatric): controllers, updates and the IR remote (based on
  [WiiIR](https://github.com/dakotath/WiiIR), SingIR and OptimizeIR by Dakota Thorpe, used with permission)
* [GodModeU](https://github.com/quatric/GodModeU) (quatric & cmyksoda): the native Wii U port this one started from

**Code included**

* [libwebp](https://chromium.googlesource.com/webm/libwebp) (Google): WebP pictures
* [dr_libs](https://github.com/mackron/dr_libs) (David Reid): WAV, MP3 and FLAC decoding
  * [minimp3](https://github.com/lieff/minimp3) (lieff)
* [FatFs](http://elm-chan.org/fsw/ff/) (ChaN): exFAT and FAT32 drives, and formatting
* [NTFS-3G](https://github.com/tuxera/ntfs-3g) (Szabolcs Szakacsits, Jean-Pierre Andre, Tuxera and others; GPL-2.0+):
  NTFS drives, from the copy in webMAN MOD's libraries (Estwald and others' PS3 port)
* [GodModeWii](https://github.com/quatric/GodModeWii) (quatric & cmyksoda): the code this port is made of, and all its
  credits
* libpng, libjpeg, zlib, libogg, libvorbis, FAAD2 and mbedTLS (ps3libraries); zlib's deflate also makes the zips
* [Logitech Harmony IR archive](https://github.com/pickysysadmin/logitech-harmony-ir-archive) (CC0): the IR remote's
  devices, packed as `irdb.dat` when a release is built
* [MoonShell](https://www.gamebrew.org/wiki/Moonshell) (Moonlight): the interface sound effects
* [TinySoundFont](https://github.com/schellingb/TinySoundFont) (Bernhard Schelling): MIDI playback
  * [SFZero](https://github.com/stevefolta/SFZero) (Steve Folta)
* TiVo: the easter-egg interface sounds (`res/tivo.bin`). The last credits page has a hint, and the code also works on
  the drive list.
* [unarr](https://github.com/selmf/unarr) (selmf and contributors, LGPL-3.0): zip, 7z and RAR readers
  * LZMA SDK (Igor Pavlov) and The Unarchiver's XADMaster code
* [Wii Turbo FTP](https://github.com/soapdishbandit/wii-turbo-ftp) (soapdishbandit): the fast wired FTP server
* [wii-mobiclip-player](https://github.com/quatric/wii-mobiclip-player) (quatric, MIT): the Mobiclip, THP and Flipnote
  players
  * FFmpeg's Mobiclip decoder (Florian Nouwt, Adib Surani, Paul B Mahol; LGPL 2.1+)
  * NanoJPEG (Martin J. Fiedler) and Tremor
* [Zstandard](https://github.com/facebook/zstd) (Meta): RVZ decoding, with xxHash and Finite State Entropy (Yann Collet)

**Formats and references**

* [dlc-wad-splitter](https://github.com/DarkMatterCore/dlc-wad-splitter) and
  [wad2bin](https://github.com/DarkMatterCore/wad2bin) (DarkMatterCore): the split DLC WAD layout, and finding the
  contents of a partial DLC WAD
* [Redump](https://redump.info) and [GameTDB](https://www.gametdb.com): the lists of known-good dumps and the covers,
  downloaded when asked for
* the Linux kernel's `hid-udraw-ps3` driver (Bastien Nocera): the uDraw GameTablet's report
* [jaames' mii-qr.py](https://gist.github.com/jaames/96ce8daa11b61b758b6b0227b55f9f78): how the 3DS / Wii U Mii QR code
  is encrypted; [3dbrew](https://www.3dbrew.org/wiki/Mii): their Mii format;
  [MiiJS](https://www.npmjs.com/package/miijs) (Stewared, ISC): the Wii to 3DS face features
* [libwbfs](https://github.com/kwiirk/wbfs) (Kwiirk, Waninkoko and others): the WBFS layout, read by GodModeU's own code
* [sacd-ripper](https://github.com/sacd-ripper/sacd-ripper) and FFmpeg's `dstdec.c`: how Super Audio CDs and DST are laid
  out, read by GodModePS3's own code
* [lzo](https://www.oberhumer.com/opensource/lzo/) / lzop (Markus Oberhumer): LZO1X
* [MII-FLOOD-2](https://github.com/fartbumpoopturd-bit/MII-FLOOD-2): the Mii Parade's layout in `RFL_DB.dat`; mii-qr:
  the idea of carrying a Mii as a QR code
* [MiiKit](https://github.com/cmyksoda/MiiKit) (cmyksoda; public domain, CC0): the Mii database and Mii Parade reader
  (`source/rfl/rflkit.c`), and the Mii face and body models (`rfldraw.c`, `rflbody.c`), drawn here by a software
  renderer after its GX setup (`rflsoft.c`)
* [mobipeg](https://github.com/quatric/mobipeg) (quatric): the audio and texture formats, and the AJPG / ODH codec
* [nintoolbox](https://github.com/quatric/nintoolbox) (quatric): file type detection and the Wii U format readers
  * GX2 tiling after aboood40091's addrlib.py, and decaf-emu's AddrLib
  * BFRES, GTX, BFLIM, BFFNT, SARC, BFSAR, BARS, NUS3AUDIO, BYML, XMB, AAMP, BFLYT
* [projectM](https://github.com/projectM-visualizer/projectm) 2.0.1 (the projectM Team, LGPL 2.1): MilkDrop presets
  in the audio player, drawn through softgl, a small software OpenGL written for it (`libpmsoft/`)
  * the MilkDrop presets are the set [WiiJukebox](https://github.com/cmyksoda/wiijukebox) (cmyksoda) bundles: presets from Scanff's
    [WiiRadio](https://github.com/scanff/wiiradio) and from projectM's own releases, by their many authors
* [QR Code generator library](https://www.nayuki.io/page/qr-code-generator-library) (Project Nayuki, MIT): the Mii QR
  codes
* [RiftWii](https://github.com/KakarottoCake/RiftWii) (KakarottoCake) and Dolphin's format description: the RVZ / WIA
  reader
* RVT2RVL and WiiBrew's key list: the development console common key for RVT WADs and discs
* ShowMiiWads (Leathl) and NUSD: what the title info screen lists for TMDs and tickets
* [VGMTrans](https://github.com/vgmtrans/vgmtrans): the RSEQ sequence layouts
**Inspiration**

* [ftpii](https://code.google.com/p/ftpii/source/list) (Joseph Jordan and contributors): the FTP idea
* [GodMode9](https://github.com/d0k3/GodMode9) (d0k3) and [GodMode9i](https://github.com/DS-Homebrew/GodMode9i)
  (DS-Homebrew): the look, feel and workflow, and the write permission colours
* MoonCalc and Morning Timer (for MoonShell): the calculator and the alarm
* [WiiXplorer](https://github.com/niuus/wiixplorer) (Dimok, niuus and contributors): the file manager reference

## Contact

* Email: [quatricsoftware@gmail.com](mailto:quatricsoftware@gmail.com)
* Discord: [discord.gg/GDsUqK498S](https://discord.gg/GDsUqK498S)

---

More open-source projects from [quatric software](https://quatricsoftware.com/).
