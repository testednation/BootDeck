# WinPE 11 Disk Patcher & Persistent Installer

A zero-dependency C/C++17 native Win32 GUI installer, offline hive/BCD patcher, WIM size analyzer, and Linux companion CLI that converts any **WinPE 11** image (such as **WinPE 11 by Xemom1 — 255.2 MB**, Microsoft ADK Windows 11 `winpe.wim`, Hiren's BootCD PE, Sergei Strelec, or PhoenixPE) into a **flat-boot, disk-installed Windows 11 OS with 100% permanent file and registry persistence across reboots**.

![WinPE 11 Disk Patcher Native Win32 GUI](screenshots/gui_native.png)

---

## 1. How WinPE 11 (Xemom1 — 255.2 MB) Is Made So Small

Full Windows 11 `install.wim` expands to **20+ GB** on disk (~5.2 GB compressed). By profiling a stock Microsoft Windows 11 ADK `winpe.wim` (14,603 files, **940.5 MiB** unique unpacked / **277.7 MiB** LZX-compressed) alongside Xemom1's **255.2 MB** x64 build, the size reduction comes from four concrete layers:

| Layer | Space Breakdown (Measured) | How It Shrinks the Image |
|---|---|---|
| **1. WinPE Core vs Full Windows 11** | `~20 GB` → **`940.5 MiB`** unpacked | Strips UWP/Store/WinRT apps, Edge/WebView2, Defender, Windows Update, System Restore, .NET GAC, Media Foundation codecs, Speech/OCR, and most inbox drivers. |
| **2. Aggressive Component Stripping** | **`940.5 MiB`** → **`~520 MiB`** unpacked | • **`Windows\WinSxS`** (`285 MiB` non-hardlinked manifests/catalogs/backups; `887.9 MiB` including hardlinks) stripped down to only essential `comctl32`/`gdiplus`/`vcruntime` SxS DLLs.<br>• **`Windows\SysWOW64`** (`39.6 MiB`) removed entirely (Xemom1 WinPE 11 is pure **x64**).<br>• **`Windows\servicing`** (`10.1 MiB`), **`COMPONENTS`** hive (`5.5 MiB`), and empty 512 KB `*.TMContainer*.regtrans-ms` logs (`~10 MiB`) removed.<br>• **`Windows\Boot`** (`38.0 MiB`, 35 locales) & **`Windows\Fonts`** (`18.6 MiB`) pruned to 1–2 locales & minimal fonts.<br>• **`wbem`** (`13.6 MiB`), **`Dism`** (`8.1 MiB`), **`CatRoot`** (`6.8 MiB`) trimmed. |
| **3. Lightweight Native Shell & Portable Tools** | **`< 15 MiB`** | Replaces XAML/ShellExperienceHost with a compact PE shell (`PECMD` / `WinXShell` / classic Explorer) plus small native Win32 tools (`7-Zip`, `PENetwork`, `ImDisk`, `Imagine`, `BootSectGui`, `DismGui`, `ChkDskGui`, `Notepad`, `Calc`, `Paint`). |
| **4. WIM Single-Instancing + High-Ratio Compression** | **`~520 MiB`** → **`255.2 MiB`** | WIM SHA-1 deduplication + **LZX (Maximum)** or **LZMS Solid (ESD)** compression shrinks the stripped tree by ~60–72% (on stock ADK `winpe.wim`, LZX alone achieves **29.5%** of unique unpacked size: `940.5 MiB → 277.7 MiB`). |

---

## 2. Why Stock Flat-Boot WinPE Loses Registry Changes — And How This Patcher Solves It

Even if you apply `boot.wim` to an NTFS disk (`DISM /Apply-Image`) and boot it flat (non-RAMDisk):

1. **FBWF (`fbwf.sys`)** is `Start = 0` (boot-start) by default, redirecting disk writes into volatile RAM.
2. **Volatile Registry Hives (`MiniNT`)**: With `BCD` `winpe=yes` (`/MININT`), `ntoskrnl.exe` mounts `SYSTEM`, `SOFTWARE`, `DEFAULT`, `SAM`, and `SECURITY` as in-memory volatile hives (`HIVE_VOLATILE`), so `RegFlushKey` never writes them back to `\Windows\System32\config\`.
3. **Why simply setting `winpe=no` fails**: Booting WinPE without `/MININT` triggers `0x0000009A (SYSTEM_LICENSE_VIOLATION)` if `SYSTEM\Setup` is altered, or stalls waiting for full Windows OOBE/logon services absent from WinPE.
4. **Winlogon resets `SetupType`**: Even if you save `HKLM\SYSTEM` live, `winlogon.exe` resets `HKLM\SYSTEM\Setup\SetupType` from `1` to `0` in memory right after starting `winpeshl.exe`, which breaks the next reboot unless restored prior to commit.

### Our Zero-Driver, Verified Persistence Architecture

`WinPE11DiskPatcher` embeds a 205 KB zero-dependency native C++ daemon (**`WinPEPersistSvc.exe`**) and applies 6 verified patches:

1. **Disable FBWF (`ControlSet001\Services\fbwf\Start = 4`)** — all filesystem writes go straight to NTFS permanently.
2. **Guarantee Boot Storage Drivers (`Start = 0`)** — forces `storahci`, `stornvme`, `disk`, `partmgr`, `volmgr`, `volmgrx`, `volsnap`, `mountmgr`, `pci`, `acpi`, `intelide`, `atapi`, `pciide` to `SERVICE_BOOT_START` and clears `StartOverride`.
3. **Configure Flat-Boot UEFI + BIOS BCD** — removes RAMDisk (`boot.wim` / `boot.sdi`), points `device` & `osdevice` directly at the NTFS partition, sets `detecthal=yes` and `winpe=yes`.
4. **Install `WinPEPersistSvc.exe` + Chain `winpeshl.ini`** — backs up any existing `winpeshl.ini` (preserving Xemom1's `PECMD` / `WinXShell` / `Explorer`) to `winpeshl.orig.ini` and runs `WinPEPersistSvc.exe`:
   - Commits **`SOFTWARE` & `DEFAULT`** using `RegSaveKeyExW(..., REG_LATEST_FORMAT)` + **`RegReplaceKeyW`** (with `smss.exe` `PendingFileRenameOperations` boot-swap fallback), while deliberately preserving ephemeral **`SAM`/`SECURITY`** hives so `lsass.exe` never triggers `0xc000021a` on reboot.
   - Commits **`Users\Default\NTUSER.DAT`** live.
   - Restores **`SetupType = 1`**, **`SystemSetupInProgress = 1`**, and **`fbwf\Start = 4`**, strips conflicting `DOS Devices\X:` / `MountedDevices` entries, then commits **`SYSTEM`** live to `\Windows\System32\config\SYSTEM`.
   - Runs automatically every 60s, on tray click ("Save All Changes Now"), via CLI (`WinPEPersistSvc.exe --save` / `--reboot` / `--shutdown`), and on `WM_QUERYENDSESSION` / `WM_ENDSESSION` / `CTRL_SHUTDOWN_EVENT`.
5. **Transparent `X:\` Compatibility** — dynamically maps `X:` via `DefineDosDeviceW` only when `%SystemDrive% != X:` (avoiding static `DOS Devices\X:` conflicts with flat-boot `X:` mounts), so hardcoded `X:\` WinPE shortcuts continue working.
6. **Optional Slimming & CompactOS** — disables `pagefile.sys` (~183 MB saved), optionally strips `Windows\servicing` + empty `.regtrans-ms` logs, and supports `/Compact` NTFS LZX compression.

---

## 3. Live QEMU Boot & Cold-Reboot Persistence Verification

We built a real GPT UEFI disk image from Microsoft Windows 11 `winpe.wim`, patched it with our tool, booted it in QEMU/OVMF, wrote a disk file (`X:\persist_marker.txt`) plus registry keys across **`HKLM\SOFTWARE`**, **`HKLM\SYSTEM`**, and **`HKCU`**, committed via `WinPEPersistSvc.exe --save`, cleanly shut down (`wpeutil shutdown`), and **cold-booted QEMU again**:

![QEMU WinPE 11 Cold-Reboot Persistence Verified](screenshots/qemu_winpe11_reboot_verified.png)

And here is **`WinPE11DiskPatcher.exe` running live inside the disk-installed WinPE 11 in QEMU**:

![WinPE11DiskPatcher Running Live on Disk-Installed WinPE 11 in QEMU](screenshots/qemu_winpe11_gui_live.png)

---

## 4. Usage

### Windows Native GUI (`WinPE11DiskPatcher.exe` x64 / `WinPE11DiskPatcher32.exe` x86)
1. Run `WinPE11DiskPatcher.exe` as Administrator.
2. Select your WinPE 11 `boot.wim` / `winpe.wim` (extract `\sources\boot.wim` from Xemom1's ISO or any WinPE 11 ISO).
3. Click **Analyze Size** to inspect WIM compression, build metadata, and size breakdown.
4. Choose your target mode:
   - **Apply WIM to NTFS Partition (Flat Boot)** — installs directly to an NTFS partition and configures UEFI+BIOS flat-boot BCD.
   - **Patch Existing WinPE Partition In-Place** — patches an already-extracted WinPE partition.
   - **Create Bootable GPT VHDX Virtual Disk** — creates, partitions, installs, and patches a ready-to-boot VHDX.
5. Click **Install & Patch to Disk** and verify with **Audit Target**.

### CLI Options (Windows & Linux)
```bash
# Inspect any WIM/ESD and print 255 MB size architecture breakdown
WinPE11DiskPatcher.exe --inspect D:\sources\boot.wim
./winpe11-patcher-linux --inspect winpe.wim

# Patch an extracted WinPE partition/directory in-place
WinPE11DiskPatcher.exe --patch E:\
./winpe11-patcher-linux --patch-dir /path/to/winpe_root

# Build a complete UEFI-bootable GPT raw disk image directly on Linux (zero root!)
./winpe11-patcher-linux --build-disk winpe.wim winpe11_persistent.img 2048

# Inside booted WinPE 11: manual commit or persistent reboot/shutdown
WinPEPersistSvc.exe --save
WinPEPersistSvc.exe --reboot
WinPEPersistSvc.exe --shutdown
```

---

## 5. Building from Source

Zero third-party libraries; compiles cleanly with MinGW-w64 (producing binaries that import **only stock Windows DLLs**):

```bash
make all      # Compiles WinPEPersistSvc.exe, x64 & x86 Win32 GUI, Linux CLI, runs PE import audit & self-test
make dist     # Packages portable ZIP, standalone EXEs, Linux binary, and SHA256SUMS.txt
```
