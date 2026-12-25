<p align="center">
  <img src="res/icon.png" width="128" height="128" alt="WinPE Disk Patcher Icon" />
</p>

<h1 align="center">WinPE Disk Patcher &amp; Persistent Installer</h1>

<p align="center">
  <strong>Turn any WinPE 7, 8, 8.1, 10, or 11 ISO/WIM (HBCD_PE, Sergei Strelec, Xemom1, Win10XPE, ADK) into a permanent, flat-boot, disk-installed OS with 100% file &amp; registry persistence across reboots.</strong>
</p>

<p align="center">
  <a href="https://github.com/testednation/WinPE11DiskPatcher/releases/latest"><img src="https://img.shields.io/github/v/release/testednation/WinPE11DiskPatcher?style=flat-square&color=2563eb" alt="Latest Release" /></a>
  <img src="https://img.shields.io/badge/WinPE-7%20%7C%208%20%7C%208.1%20%7C%2010%20%7C%2011-0ea5e9?style=flat-square" alt="WinPE 7-11" />
  <img src="https://img.shields.io/badge/Arch-x64%20%26%20x86-10b981?style=flat-square" alt="x64 and x86" />
  <img src="https://img.shields.io/badge/Dependencies-Zero%20(Stock%20Win32)-6366f1?style=flat-square" alt="Zero Dependencies" />
  <a href="https://github.com/testednation/WinPE11DiskPatcher/actions"><img src="https://img.shields.io/github/actions/workflow/status/testednation/WinPE11DiskPatcher/release.yml?style=flat-square&label=CI%20Build%20%26%20Verify" alt="CI Status" /></a>
</p>

<p align="center">
  <img src="screenshots/gui_native.png" alt="WinPE Disk Patcher Native Win32 GUI" />
</p>

---

## Highlights

- **Zero-Dependency Native C/C++17 Win32 GUI (`x64` & `x86`) + Linux CLI** — imports **only stock Windows DLLs** (`kernel32`, `user32`, `gdi32`, `gdiplus`, `advapi32`, `comctl32`, `comdlg32`, `shell32`, `ole32`, `dwmapi`), runs natively on **Windows 7 SP1 through Windows 11**.
- **Permanent Disk & Registry Persistence Without Kernel Drivers** — embeds both `x64` and `x86` builds of **`WinPEPersistSvc.exe`**, disables FBWF (`Start=4`), and commits **`HKLM\SOFTWARE`**, **`HKLM\SYSTEM`**, **`HKU\.DEFAULT`**, and **`Users\Default\NTUSER.DAT` (`HKCU`)** across cold reboots while preserving ephemeral `SAM`/`SECURITY` hives.
- **Universal WinPE 7–11 & Distro Auto-Detection** — automatically identifies **Hiren's BootCD PE (`HBCD_PE`)**, **Sergei Strelec (`SSTR`)**, **Xemom1 Universal WinPE 7/8/10/11 (`W8PE/*.wim` & `PeSoft`)**, **Win10XPE / Win11XPE / PhoenixPE**, **Gandalf's PE**, **MediCat / Bob.Omb**, **Win7PE SE / Win8PE SE**, and **Microsoft ADK WinPE 3.x–11**.
- **Automatic ISO Companion Copy & `X:\` / `Y:\` Drive Mapping** — copies external ISO folders (`HBCD_PE.ini`, `HBCD_PE\`, `Programs\`, `CustomDrivers\`, `SSTR\MInst\`, `W8PE\PeSoft\`, `CdUsb.y`, `Apps\`, `Tools\`) to the target NTFS disk and maps `Y:\` / `X:\` dynamically at boot so all portable desktop & Start Menu tools work standalone with no USB or ISO attached.
- **End-to-End Verified in QEMU OVMF UEFI** — tested across cold reboots on **Xemom1 Universal WinPE (`64.wim` — 157.8 MiB)**, **official Hiren's BootCD PE x64 v2.0.2 (Windows 11 Build 22621)**, and **Microsoft Windows 11 ADK `winpe.wim`**.

---

## 1. Live QEMU Functional Test & Cold-Reboot Verification

### A. Real Xemom1 Universal WinPE ISO (`W8PE/64.wim` — 157.8 MiB) Deployed to Permanent GPT Disk
Deployed **`Windows_7_10PE_x86x64(EFI)_Universal_11.02.2017_by_Xemom1.iso`** (`748.7 MiB` multi-WIM ISO containing `64.wim` **157.8 MiB** Win8 x64, `10.wim` **138.1 MiB** Win10 x86, `86.wim` **113.1 MiB** Win8 x86, `XM86.wim` **101.8 MiB** Win7 x86 + `229 MB` `W8PE/PeSoft`) directly to a 1.3 GB GPT NTFS disk (`zero RAMDisk`, `zero FBWF`, `no ISO attached`) and booted in QEMU OVMF UEFI:

**UEFI Flat-Boot — Xemom1 `PECMD` Driver Loader Splash (`32s` directly off GPT disk):**
![Deployed Xemom1 WinPE UEFI Boot Splash](screenshots/qemu_xemom1_boot_splash.png)

**Boot #1 — Full Xemom1 Explorer Desktop (`49s`, Dism++, TrueImage 2017, WinNTSetup, Total Commander, Disk Director 12, `Fixed [X]` + `Fixed [Y]` mapped from `W8PE/PeSoft` while `WinPEPersistSvc.exe` commits `SOFTWARE`/`DEFAULT` with singleton mutex guarding `PECMD`'s secondary `winpeshl.exe` call):**
![Deployed Xemom1 WinPE Boot #1 Live Desktop](screenshots/qemu_xemom1_desktop.png)

**Cold Reboot #2 — Clean Reboot Back to Full Desktop (`49s`) with `Found device y: Fixed [WinPEDisk]` & Persistent Desktop Files Surviving Across Cold Reboot:**
![Deployed Xemom1 WinPE Cold Reboot Verified](screenshots/qemu_xemom1_cold_reboot.png)

### B. Real Hiren's BootCD PE x64 v2.0.2 ISO Deployed to Permanent GPT Disk
Deployed the official **4.3 GB `HBCD_PE_x64_v2.0.2.iso`** (Windows 11 Build `22621`, `4.24 GB` unpacked `boot.wim` + `2.6 GB` `Programs/` + `HBCD_PE/` + `HBCD_PE.ini` + `CustomDrivers/`) directly to a 9.0 GB GPT NTFS disk (`zero RAMDisk`, `zero FBWF`, `no ISO attached`) and booted in QEMU OVMF UEFI:

**UEFI Flat-Boot Directly Off Persistent GPT Hard Disk (`Boot0001 UEFI QEMU HARDDISK`):**
![Deployed HBCD_PE v2.0.2 UEFI Boot Screen](screenshots/qemu_hbcd_pe_boot.png)

**Boot #1 — Full Hiren's BootCD PE 2.0.2 Desktop & Start Menu (all 15+ HBCD tool categories loaded from overlaid disk `/Programs` + `Y:\ -> X:\` mapping while `WinPEPersistSvc.exe` commits `SOFTWARE`, `DEFAULT`, `NTUSER.DAT`, and `SYSTEM`):**
![Deployed HBCD_PE v2.0.2 Live Desktop and Start Menu](screenshots/qemu_hbcd_pe_desktop_startmenu.png)

**Cold Reboot #2 — Clean Reboot Back to Full Desktop (`162s`, Chrome, Firefox, HBCD PE Menu, Control Panel, CMD) After 4-Hive Persistence Commit:**
![Deployed HBCD_PE v2.0.2 Cold Reboot Verified](screenshots/qemu_hbcd_pe_cold_reboot.png)

### C. Microsoft ADK WinPE 11 — 4-Layer Cold-Reboot Persistence & Live Patcher GUI
Verified permanent survival across cold reboot for **NTFS disk files**, **`HKLM\SOFTWARE`**, **`HKLM\SYSTEM`**, **`HKCU`**, and live **`Y:\HBCD_PE.ini`** mapping:

![QEMU WinPE Cold-Reboot Persistence Verified](screenshots/qemu_winpe11_reboot_verified.png)

And **`WinPE Disk Patcher` running live inside the disk-installed persistent WinPE in QEMU**:

![WinPE Disk Patcher Running Live in QEMU](screenshots/qemu_winpe11_gui_live.png)

---

## 2. Universal WinPE 7–11 & Custom Distro Compatibility Matrix

| WinPE Generation / Distro | Arch | Boot / Storage Handling | Shell & Companion Tool Persistence |
|---|---|---|---|
| **Windows 7 PE (WinPE 3.0 / 3.1)** (`Build 7600–7601`) | x64 & **x86** | Forces `msahci`, `iaStor`, `iaStorV`, `nvstor`, `amdide`, `viaide`, `intelide`, `pciide`, `atapi`, `ataport`, `disk`, `partmgr`, `volmgr` to `Start=0`. Auto-disables CompactOS (`/Compact`). Uses MBR/BIOS for Win7 x86, UEFI+BIOS for Win7 x64. | Auto-injects arch-matched **x86** or **x64** `WinPEPersistSvc.exe` (targets Windows 7 SP1+ API, `0x0601`). Preserves custom `SYSTEM\Setup\CmdLine` (e.g. `PEShell.exe` in Win7PE SE) into `winpe_orig_cmdline.txt`. |
| **Windows 8 / 8.1 PE (WinPE 4.0 / 5.x)** (`Build 9200 / 9600`) | x64 & **x86** | Forces `storahci`, `stornvme`, `UASPStor`, `msahci`, `disk`, `partmgr`, `volmgr` `Start=0`; auto-disables CompactOS. | Preserves `winpeshl.ini` & custom `CmdLine`, injects arch-matched `WinPEPersistSvc.exe`. |
| **Windows 10 / 11 PE (ADK / Xemom1)** (`Build 10240–26100+`) | x64 & **x86** | Forces `storahci`, `stornvme`, `vmbus`, `storvsc`, `viostor`, `vioscsi`, `disk`, `partmgr`, `volmgr` `Start=0`; supports optional NTFS CompactOS (`/Compact`). | Disables FBWF (`Start=4`), commits `SOFTWARE`, `DEFAULT`, `SYSTEM`, and `Users\Default\NTUSER.DAT` across cold reboots. |
| **Hiren's BootCD PE (`HBCD_PE`)** | x64 | Auto-detects `HBCD_PE.ini`, `HBCD_PE\`, `Programs\`, `CustomDrivers\`, `Version.txt` and copies them to the installed disk. | Preserves `winpeshl.ini` (`HBCD_PE_Start.exe` / `PECMD.exe`) -> `winpeshl.orig.ini` and dynamically maps **`Y:\` → `%SystemDrive%\`** at boot. |
| **Sergei Strelec (`SSTR`)** | x64 & **x86** | Auto-detects `SSTR\strelec*.wim` (WinPE 8/10/11) and copies `SSTR\MInst\` to the target disk. | Chains `PECMD` / `MInst` via `winpeshl.orig.ini` and maps **`Y:\`** dynamically. |
| **Win10XPE / Win11XPE / PhoenixPE / Gandalf / MediCat** | x64 & **x86** | Auto-detects `CdUsb.y`, `Programs\`, `PEPrograms\`, `Apps\`, `Tools\`, `PortableApps\`, `WinXShell.exe`, `PECMD.exe`. | Copies external companion folders, chains `winpeshl.orig.ini` / `winpe_orig_cmdline.txt`, and maps **`X:\`** & **`Y:\`** dynamically. |

---

## 3. How WinPE 11 (Xemom1 — 255.2 MB) Is Made So Small

Full Windows 11 `install.wim` expands to **20+ GB** on disk (~5.2 GB compressed). Profiling stock Microsoft Windows 11 ADK `winpe.wim` (14,603 files, **940.5 MiB** unique unpacked / **277.7 MiB** LZX-compressed) alongside Xemom1's **255.2 MB** x64 build reveals four concrete size-reduction layers:

| Layer | Space Breakdown (Measured) | How It Shrinks the Image |
|---|---|---|
| **1. WinPE Core vs Full Windows 11** | `~20 GB` → **`940.5 MiB`** unpacked | Strips UWP/Store/WinRT apps, Edge/WebView2, Defender, Windows Update, System Restore, .NET GAC, Media Foundation codecs, Speech/OCR, and most inbox drivers. |
| **2. Aggressive Component Stripping** | **`940.5 MiB`** → **`~520 MiB`** unpacked | • **`Windows\WinSxS`** (`285 MiB` non-hardlinked manifests/catalogs/backups; `887.9 MiB` incl. hardlinks) pruned to essential `comctl32`/`gdiplus`/`vcruntime` SxS DLLs.<br>• **`Windows\SysWOW64`** (`39.6 MiB`) removed (pure **x64**).<br>• **`Windows\servicing`** (`10.1 MiB`), **`COMPONENTS`** (`5.5 MiB`), and empty 512 KB `*.regtrans-ms` logs (`~10 MiB`) deleted.<br>• **`Windows\Boot`** (`38.0 MiB`, 35 locales) & **`Windows\Fonts`** (`18.6 MiB`) pruned.<br>• **`wbem`** (`13.6 MiB`), **`Dism`** (`8.1 MiB`), **`CatRoot`** (`6.8 MiB`) trimmed. |
| **3. Lightweight Native Shell & Portable Tools** | **`< 15 MiB`** | Replaces XAML/ShellExperienceHost with `PECMD` / `WinXShell` / classic Explorer + compact Win32 utilities (`7-Zip`, `PENetwork`, `ImDisk`, `DismGui`, etc.). |
| **4. WIM Single-Instancing + High-Ratio Compression** | **`~520 MiB`** → **`255.2 MiB`** | WIM SHA-1 deduplication + **LZX Max** or **LZMS Solid (ESD)** shrinks the stripped tree by ~60–72% (stock ADK LZX achieves **29.5%**: `940.5 MiB → 277.7 MiB`). |

---

## 4. How Permanent Disk & Registry Persistence Works (Zero Drivers)

Even after applying `boot.wim` to an NTFS partition (`DISM /Apply-Image`) and booting flat (no RAMDisk):
1. **FBWF (`fbwf.sys`)** starts at boot (`Start = 0`) and redirects NTFS writes to volatile RAM.
2. **Volatile `MiniNT` Hives**: Under `BCD` `winpe=yes`, `ntoskrnl.exe` mounts `SYSTEM`, `SOFTWARE`, `DEFAULT`, `SAM`, and `SECURITY` as volatile (`HIVE_VOLATILE`).
3. **Winlogon resets `SetupType`**: After launching `winpeshl.exe`, `winlogon.exe` resets `HKLM\SYSTEM\Setup\SetupType` from `1` to `0` in memory — breaking the next reboot unless restored before saving `SYSTEM`.

`WinPE11DiskPatcher` embeds both **x64** and **x86** builds of **`WinPEPersistSvc.exe`** and applies 6 verified patches:
1. **Disable FBWF (`ControlSet001\Services\fbwf\Start = 4`)** — all disk writes persist directly to NTFS.
2. **Guarantee Win7–11 Boot Storage Drivers (`Start = 0`)** — covers both legacy Win7 (`msahci`, `iaStor`, `nvstor`, `pciide`, `atapi`) and modern Win8–11 (`storahci`, `stornvme`, `UASPStor`, `vmbus`, `storvsc`, `viostor`).
3. **Configure Flat-Boot UEFI + BIOS BCD** — removes RAMDisk (`boot.wim` / `boot.sdi`), sets `detecthal=yes`, `winpe=yes`, `nointegritychecks=on`, `testsigning=on`, and distro-specific boot title; automatically detects `winload.efi` at either `System32\` or `System32\Boot\` and falls back to ISO `efi/boot/bootx64.efi` + `BCD` on ultra-slim WIMs (e.g. Xemom1).
4. **Install Arch-Matched `WinPEPersistSvc.exe` + Chain Original Shell**:
   - Preserves custom `SYSTEM\Setup\CmdLine` (`PEShell.exe` / `PECMD.exe`) into `winpe_orig_cmdline.txt` AND existing `winpeshl.ini` (`HBCD_PE_Start.exe`, `PECMD`, `WinXShell`) into `winpeshl.orig.ini`.
   - Guards against recursion via a named singleton mutex (`Global\WinPEPersistSvc_Daemon_Singleton`) when `PECMD.INI` re-invokes `winpeshl.exe` (`wpeinit.exe`).
   - Commits **`SOFTWARE` & `DEFAULT`** via `RegSaveKeyExW` + **`RegReplaceKeyW`** (with `smss.exe` `PendingFileRenameOperations` fallback), leaving ephemeral `SAM`/`SECURITY` untouched so `lsass.exe` never hits `0xc000021a`.
   - Commits **`Users\Default\NTUSER.DAT` (`HKCU`)** live.
   - On **Windows 10/11 (NT 10.0+)**, restores `SetupType = 1`, `SystemSetupInProgress = 1`, disables RAMDisk/FBWF drivers (`fbwf`, `firadisk`, `winvblk`, `svbus`), strips conflicting `DOS Devices\X:` / `MountedDevices` / `Respecialize` / `LsaPid`, and commits **`SYSTEM`** live; on **Windows 7/8/8.1 (NT 6.x)**, preserves the clean patched `SYSTEM` hive on disk while committing `SOFTWARE`, `DEFAULT`, `NTUSER.DAT`, and NTFS files so NT 6.x boots cleanly every cold reboot.
   - Syncs every 60s, on tray click, via CLI (`--save` / `--reboot` / `--shutdown`), and on `WM_QUERYENDSESSION` / `WM_ENDSESSION` / `CTRL_SHUTDOWN_EVENT`.
5. **Dynamic `X:\` & `Y:\` Compatibility** — maps `X:` via `DefineDosDeviceW` only when `%SystemDrive% != X:`, and maps `Y:` when `HBCD_PE.ini` / `CdUsb.y` / `SSTR\MInst` / `W8PE\PeSoft` / `Programs` exists on the boot disk.
6. **External Companion Copy & CompactOS Guard** — copies HBCD/Strelec/XPE companion folders to the target disk, disables `pagefile.sys`, and auto-guards `/Compact` to Windows 10/11 only.

---

## 5. Built-In Native C++17 Boot & Disk Utilities (Zero External EXEs)

Even inside ultra-slim WinPE images where `bcdboot.exe`, `bcdedit.exe`, `diskpart.exe`, `bootsect.exe`, and `dism.exe` have been stripped out, `WinPE11DiskPatcher` implements every required boot and disk utility natively in pure C++17 (with zero non-Windows DLL imports):

| Built-In C++17 Module | Replaces | How It Works (Windows & Linux) |
|---|---|---|
| **`src/bcd_utils.h`** + **`src/regf_hive.h`** | `bcdboot.exe`, `bcdedit.exe` | Copies UEFI (`bootmgfw.efi` → `EFI\Microsoft\Boot` & `EFI\Boot\bootx64/ia32.efi`, `Fonts`, `en-US`) and BIOS (`bootmgr`) files with slim-ISO fallback, queries live GPT/MBR partition geometry via `IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS` + `IOCTL_DISK_GET_DRIVE_LAYOUT_EX`, synthesizes a clean Windows `regf` BCD hive from scratch if `BCD-Template` is absent, and edits BCD elements natively (`RegLoadKeyW` on Windows / `libhivex` on Linux). |
| **`src/win_diskpart.h`** | `diskpart.exe`, `format.com`, `dism.exe` | Dynamically loads stock OS `virtdisk.dll` (`CreateVirtualDisk`/`AttachVirtualDisk`/`DetachVirtualDisk`), partitions via `IOCTL_DISK_CREATE_DISK` + `IOCTL_DISK_SET_DRIVE_LAYOUT_EX`, discovers PnP volumes (`FindFirstVolumeW`), dynamically allocates unused drive letters (`SetVolumeMountPointW`), formats NTFS/FAT32 via `fmifs.dll!FormatEx`, and applies WIM images natively with live progress via `wimgapi.dll`. Also provides a raw-image `diskpart` script engine on Linux & Windows. |
| **`src/gpt_mbr.h`** | `sgdisk`, `bootsect.exe`, `dd`, `truncate` | Pure C++ Protective MBR + Primary/Backup GPT writer/reader (IEEE 802.3 CRC32), Legacy MBR partition writer, and authentic 440-byte NT6 x86 LBA+CHS MBR bootstrap + NTFS/FAT32 VBR updater (`bootsect /nt60`). |
| **`src/fat32_fs.h`** | `mkfs.vfat`, `mmd`, `mcopy` | Pure C++ FAT32 formatter (BPB, FSInfo, dual FATs, cluster count ≥ 65,525 per UEFI spec) and VFAT Long-File-Name directory/file writer & reader. Verified live in QEMU OVMF UEFI booting a 100% C++-built GPT + FAT32 + scratch-synthesized `regf` BCD disk straight to the desktop. |

---

## 6. Quick Start & Building from Source

### Download Precompiled Binaries
Grab the latest portable ZIP or standalone executables from [GitHub Releases](https://github.com/testednation/WinPE11DiskPatcher/releases/latest) (`WinPE11DiskPatcher.exe` x64, `WinPE11DiskPatcher32.exe` x86, `WinPEPersistSvc.exe` x64/x86, `winpe11-patcher-linux`, and `SHA256SUMS.txt`).

### Windows GUI
1. Extract your WinPE 7–11 ISO (e.g. **HBCD_PE**, **WinPE 11 by Xemom1**, **Sergei Strelec**, or **ADK**) to a folder.
2. Run **`WinPE11DiskPatcher.exe`** as Administrator, select `sources\boot.wim` (or `SSTR\strelec*.wim` / `W8PE\64.wim`), click **Analyze WIM**, pick your target NTFS partition or VHDX path, and click **Install & Patch to Disk**.

### CLI & Built-In Boot Utilities (Windows & Linux)
```bash
# Inspect any WinPE 7-11 WIM/ESD (HBCD_PE, Sergei Strelec, Xemom1, ADK, Win7PE SE)
WinPE11DiskPatcher.exe --inspect D:\HBCD_PE_x64\sources\boot.wim
./winpe11-patcher-linux --detect /path/to/HBCD_PE/sources/boot.wim

# Patch an extracted WinPE 7-11 partition/directory in-place
WinPE11DiskPatcher.exe --patch E:\
./winpe11-patcher-linux --patch-dir /path/to/winpe_root

# Build a complete UEFI-bootable GPT raw disk image directly on Linux (pure C++ GPT+FAT32+BCD, zero root)
./winpe11-patcher-linux --build-disk /path/to/HBCD_PE/sources/boot.wim hbcd_persistent.img 9216

# Built-in C++ bcdboot, bcdedit, diskpart, bootsect, mkfat32 & wimgapi WIM apply:
WinPE11DiskPatcher.exe --bcdboot E:\Windows /s W: /f ALL
WinPE11DiskPatcher.exe --bcdedit /store W:\EFI\Microsoft\Boot\BCD /enum all
WinPE11DiskPatcher.exe --bcdedit /store W:\EFI\Microsoft\Boot\BCD /set {default} winpe yes
WinPE11DiskPatcher.exe --diskpart -c "list disk; list volume"
WinPE11DiskPatcher.exe --bootsect /nt60 E: /mbr
WinPE11DiskPatcher.exe --apply-wim D:\sources\boot.wim 1 E:\

# Linux native C++ boot/disk utility subcommands:
./winpe11-patcher-linux --bcdedit /createstore /tmp/BCD
./winpe11-patcher-linux --bcdboot /tmp/BCD <disk-guid> <esp-guid> <os-guid> UEFI "Persistent WinPE"
./winpe11-patcher-linux --bcdedit /store /tmp/BCD /enum all
./winpe11-patcher-linux --diskpart -c 'create vdisk file="/tmp/d.img" maximum=128; convert gpt; create partition efi size=64; format quick fs=fat32 label="ESP"; create partition primary; list disk'
./winpe11-patcher-linux --mkfat32 /tmp/esp.img 100 ESP
./winpe11-patcher-linux --bootsect /nt60 /tmp/d.img /mbr

# Inside booted WinPE: manual commit or persistent reboot/shutdown
WinPEPersistSvc.exe --save
WinPEPersistSvc.exe --reboot
WinPEPersistSvc.exe --shutdown
```

### Build from Source
```bash
make all      # Compiles x64/x86 WinPEPersistSvc + Win32 GUI + Linux CLI, runs PE import audit & self-test
make dist     # Packages portable ZIP, standalone EXEs, Linux binary, and SHA256SUMS.txt
```
