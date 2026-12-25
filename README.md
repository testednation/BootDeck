# WinPE Disk Patcher & Persistent Installer (WinPE 7–11)

A zero-dependency C/C++17 native Win32 GUI installer, offline hive/BCD patcher, WIM analyzer, and Linux companion CLI that converts **any Windows PE 7, 8, 8.1, 10, or 11 (x64 & x86)** image — including **Hiren's BootCD PE (`HBCD_PE`)**, **Sergei Strelec (`SSTR`)**, **WinPE 11 by Xemom1 (`255.2 MB`)**, **Win10XPE / Win11XPE / PhoenixPE**, **Gandalf's PE**, **MediCat / Bob.Omb**, **Win7PE SE / Win8PE SE**, and **Microsoft ADK WinPE 3.x–11** — into a **flat-boot, disk-installed OS with 100% permanent file and registry persistence across reboots**.

![WinPE Disk Patcher Native Win32 GUI](screenshots/gui_native.png)

---

## 1. Universal WinPE 7–11 & Custom Distro Compatibility Matrix

| WinPE Generation / Distro | Arch | Boot / Storage Handling | Shell & Companion Tool Persistence |
|---|---|---|---|
| **Windows 7 PE (WinPE 3.0 / 3.1)** (`Build 7600–7601`) | x64 & **x86** | Forces `msahci`, `iaStor`, `iaStorV`, `nvstor`, `amdide`, `viaide`, `intelide`, `pciide`, `atapi`, `ataport`, `disk`, `partmgr`, `volmgr` to `Start=0`. Auto-disables CompactOS (`/Compact`). Uses MBR/BIOS for Win7 x86, UEFI+BIOS for Win7 x64. | Auto-injects arch-matched **x86** or **x64** `WinPEPersistSvc.exe` (targets Windows 7 SP1+ API, `0x0601`). Preserves custom `SYSTEM\Setup\CmdLine` (e.g. `PEShell.exe` in Win7PE SE) into `winpe_orig_cmdline.txt`. |
| **Windows 8 / 8.1 PE (WinPE 4.0 / 5.x)** (`Build 9200 / 9600`) | x64 & **x86** | Forces `storahci`, `stornvme`, `UASPStor`, `msahci`, `disk`, `partmgr`, `volmgr` `Start=0`; auto-disables CompactOS. | Preserves `winpeshl.ini` & custom `CmdLine`, injects arch-matched `WinPEPersistSvc.exe`. |
| **Windows 10 / 11 PE (ADK / Xemom1)** (`Build 10240–26100+`) | x64 & **x86** | Forces `storahci`, `stornvme`, `vmbus`, `storvsc`, `viostor`, `vioscsi`, `disk`, `partmgr`, `volmgr` `Start=0`; supports optional NTFS CompactOS (`/Compact`). | Disables FBWF (`Start=4`), commits `SOFTWARE`, `DEFAULT`, `SYSTEM`, and `Users\Default\NTUSER.DAT` across cold reboots. |
| **Hiren's BootCD PE (`HBCD_PE`)** | x64 | Auto-detects `HBCD_PE.ini` & `Programs\`. Copies companion files/folders from ISO/USB root to the installed disk. | Preserves `winpeshl.ini` (`PECMD.exe MAIN pecmd.ini`) -> `winpeshl.orig.ini` and dynamically maps **`Y:\` → `%SystemDrive%\`** at boot so all HBCD desktop/Start Menu tools work standalone without USB/ISO! |
| **Sergei Strelec (`SSTR`)** | x64 & **x86** | Auto-detects `SSTR\strelec*.wim` (WinPE 8/10/11) and copies `SSTR\MInst\` to the target disk. | Chains `PECMD` / `MInst` via `winpeshl.orig.ini` and maps **`Y:\`** dynamically. |
| **Win10XPE / Win11XPE / PhoenixPE / Gandalf / MediCat** | x64 & **x86** | Auto-detects `CdUsb.y`, `Programs\`, `PEPrograms\`, `Apps\`, `Tools\`, `PortableApps\`, `WinXShell.exe`, `PECMD.exe`. | Copies external companion folders, chains `winpeshl.orig.ini` / `winpe_orig_cmdline.txt`, and maps **`X:\`** & **`Y:\`** dynamically. |

---

## 2. How WinPE 11 (Xemom1 — 255.2 MB) Is Made So Small

Full Windows 11 `install.wim` expands to **20+ GB** on disk (~5.2 GB compressed). Profiling stock Microsoft Windows 11 ADK `winpe.wim` (14,603 files, **940.5 MiB** unique unpacked / **277.7 MiB** LZX-compressed) alongside Xemom1's **255.2 MB** x64 build shows four concrete size-reduction layers:

| Layer | Space Breakdown (Measured) | How It Shrinks the Image |
|---|---|---|
| **1. WinPE Core vs Full Windows 11** | `~20 GB` → **`940.5 MiB`** unpacked | Strips UWP/Store/WinRT apps, Edge/WebView2, Defender, Windows Update, System Restore, .NET GAC, Media Foundation codecs, Speech/OCR, and most inbox drivers. |
| **2. Aggressive Component Stripping** | **`940.5 MiB`** → **`~520 MiB`** unpacked | • **`Windows\WinSxS`** (`285 MiB` non-hardlinked manifests/catalogs/backups; `887.9 MiB` incl. hardlinks) pruned to essential `comctl32`/`gdiplus`/`vcruntime` SxS DLLs.<br>• **`Windows\SysWOW64`** (`39.6 MiB`) removed (pure **x64**).<br>• **`Windows\servicing`** (`10.1 MiB`), **`COMPONENTS`** (`5.5 MiB`), and empty 512 KB `*.regtrans-ms` logs (`~10 MiB`) deleted.<br>• **`Windows\Boot`** (`38.0 MiB`, 35 locales) & **`Windows\Fonts`** (`18.6 MiB`) pruned.<br>• **`wbem`** (`13.6 MiB`), **`Dism`** (`8.1 MiB`), **`CatRoot`** (`6.8 MiB`) trimmed. |
| **3. Lightweight Native Shell & Portable Tools** | **`< 15 MiB`** | Replaces XAML/ShellExperienceHost with `PECMD` / `WinXShell` / classic Explorer + compact Win32 utilities (`7-Zip`, `PENetwork`, `ImDisk`, `DismGui`, etc.). |
| **4. WIM Single-Instancing + High-Ratio Compression** | **`~520 MiB`** → **`255.2 MiB`** | WIM SHA-1 deduplication + **LZX Max** or **LZMS Solid (ESD)** shrinks the stripped tree by ~60–72% (stock ADK LZX achieves **29.5%**: `940.5 MiB → 277.7 MiB`). |

---

## 3. How Permanent Disk & Registry Persistence Works (Zero Drivers)

Even after applying `boot.wim` to an NTFS partition (`DISM /Apply-Image`) and booting flat (no RAMDisk):
1. **FBWF (`fbwf.sys`)** starts at boot (`Start = 0`) and redirects NTFS writes to volatile RAM.
2. **Volatile `MiniNT` Hives**: Under `BCD` `winpe=yes`, `ntoskrnl.exe` mounts `SYSTEM`, `SOFTWARE`, `DEFAULT`, `SAM`, and `SECURITY` as volatile (`HIVE_VOLATILE`).
3. **Winlogon resets `SetupType`**: After launching `winpeshl.exe`, `winlogon.exe` resets `HKLM\SYSTEM\Setup\SetupType` from `1` to `0` in memory — breaking the next reboot unless restored before saving `SYSTEM`.

`WinPE11DiskPatcher` embeds both **x64** and **x86** builds of **`WinPEPersistSvc.exe`** and applies 6 verified patches:
1. **Disable FBWF (`ControlSet001\Services\fbwf\Start = 4`)** — all disk writes persist directly to NTFS.
2. **Guarantee Win7–11 Boot Storage Drivers (`Start = 0`)** — covers both legacy Win7 (`msahci`, `iaStor`, `nvstor`, `pciide`, `atapi`) and modern Win8–11 (`storahci`, `stornvme`, `UASPStor`, `vmbus`, `storvsc`, `viostor`).
3. **Configure Flat-Boot UEFI + BIOS BCD** — removes RAMDisk (`boot.wim` / `boot.sdi`), sets `detecthal=yes`, `winpe=yes`, and distro-specific boot title.
4. **Install Arch-Matched `WinPEPersistSvc.exe` + Chain Original Shell**:
   - Preserves custom `SYSTEM\Setup\CmdLine` (`PEShell.exe` / `PECMD.exe`) into `winpe_orig_cmdline.txt` AND existing `winpeshl.ini` into `winpeshl.orig.ini`.
   - Commits **`SOFTWARE` & `DEFAULT`** via `RegSaveKeyExW` + **`RegReplaceKeyW`** (with `smss.exe` `PendingFileRenameOperations` fallback), leaving ephemeral `SAM`/`SECURITY` untouched so `lsass.exe` never hits `0xc000021a`.
   - Commits **`Users\Default\NTUSER.DAT` (`HKCU`)** live.
   - Restores **`SetupType = 1`**, **`SystemSetupInProgress = 1`**, and **`fbwf\Start = 4`**, strips conflicting `DOS Devices\X:` / `MountedDevices`, then commits **`SYSTEM`** live.
   - Syncs every 60s, on tray click, via CLI (`--save` / `--reboot` / `--shutdown`), and on `WM_QUERYENDSESSION` / `WM_ENDSESSION` / `CTRL_SHUTDOWN_EVENT`.
5. **Dynamic `X:\` & `Y:\` Compatibility** — maps `X:` via `DefineDosDeviceW` only when `%SystemDrive% != X:`, and maps `Y:` when `HBCD_PE.ini` / `CdUsb.y` / `SSTR\MInst` / `Programs` exists on the boot disk.
6. **External Companion Copy & CompactOS Guard** — copies HBCD/Strelec/XPE companion folders to the target disk, disables `pagefile.sys`, and auto-guards `/Compact` to Windows 10/11 only.

---

## 4. Live QEMU Functional Test & Cold-Reboot Verification

### A. Real Hiren's BootCD PE x64 v2.0.2 ISO Deployed to Permanent GPT Disk
Deployed the official **4.3 GB `HBCD_PE_x64_v2.0.2.iso`** (Windows 11 Build `22621`, `4.24 GB` unpacked `boot.wim` + `2.6 GB` `Programs/` + `HBCD_PE/` + `HBCD_PE.ini` + `CustomDrivers/`) directly to a 9 GB GPT NTFS disk (`zero RAMDisk`, `zero FBWF`, `no ISO attached`) and booted in QEMU OVMF UEFI:

**UEFI Flat-Boot Directly Off Persistent GPT Hard Disk (`Boot0001 UEFI QEMU HARDDISK`):**
![Deployed HBCD_PE v2.0.2 UEFI Boot Screen](screenshots/qemu_hbcd_pe_boot.png)

**Boot #1 — Full Hiren's BootCD PE 2.0.2 Desktop & Start Menu (all 15+ HBCD tool categories loaded from overlaid disk `/Programs` + `Y:\ -> X:\` mapping while `WinPEPersistSvc.exe` commits `SOFTWARE`, `DEFAULT`, `NTUSER.DAT`, and `SYSTEM`):**
![Deployed HBCD_PE v2.0.2 Live Desktop and Start Menu](screenshots/qemu_hbcd_pe_desktop_startmenu.png)

**Cold Reboot #2 — Clean Reboot Back to Full Desktop (Chrome, Firefox, HBCD PE Menu, Control Panel, CMD) After 4-Hive Persistence Commit:**
![Deployed HBCD_PE v2.0.2 Cold Reboot Verified](screenshots/qemu_hbcd_pe_cold_reboot.png)

### B. Microsoft ADK WinPE 11 — 4-Layer Cold-Reboot Persistence & Live Patcher GUI
Verified permanent survival across cold reboot for **NTFS disk files**, **`HKLM\SOFTWARE`**, **`HKLM\SYSTEM`**, **`HKCU`**, and live **`Y:\HBCD_PE.ini`** mapping:

![QEMU WinPE Cold-Reboot Persistence Verified](screenshots/qemu_winpe11_reboot_verified.png)

And **`WinPE Disk Patcher` running live inside the disk-installed persistent WinPE in QEMU**:

![WinPE Disk Patcher Running Live in QEMU](screenshots/qemu_winpe11_gui_live.png)

---

## 5. Usage & Building from Source

```bash
# Inspect any WinPE 7-11 WIM/ESD (HBCD_PE, Sergei Strelec, Xemom1, ADK, Win7PE SE)
WinPE11DiskPatcher.exe --inspect D:\HBCD_PE_x64\sources\boot.wim
./winpe11-patcher-linux --detect /path/to/HBCD_PE/sources/boot.wim

# Patch an extracted WinPE 7-11 partition/directory in-place
WinPE11DiskPatcher.exe --patch E:\
./winpe11-patcher-linux --patch-dir /path/to/winpe_root

# Build a complete UEFI-bootable GPT raw disk image directly on Linux (zero root)
./winpe11-patcher-linux --build-disk winpe.wim winpe_persistent.img 2048

# Build all x64 + x86 binaries (Win7 SP1+ compatible, zero non-Windows DLLs)
make dist
```
