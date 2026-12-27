<p align="center">
  <img src="res/icon.png" width="136" height="136" alt="BootDeck Icon" />
</p>

<h1 align="center">BootDeck</h1>

<p align="center">
  <strong>All-in-one zero-dependency C++17 Win32 Studio &amp; Linux CLI: install any WinPE 7–11 (HBCD_PE, Sergei Strelec, Xemom1, XPE, ADK) permanently to disk, deploy full Windows 7–11 OS or repair Boot-Only (WinNTSetup-style), manage boot menus with EasyBCD &amp; BOOTICE features (VHDX, WIM RAMDisk, UEFI NVRAM, Backup/Restore), and run native C++ DiskPart, BootSect &amp; FAT32 with zero external EXEs.</strong>
</p>

<p align="center">
  <a href="https://github.com/testednation/BootDeck/releases/latest"><img src="https://img.shields.io/github/v/release/testednation/BootDeck?style=flat-square&color=0284c7" alt="Latest Release" /></a>
  <img src="https://img.shields.io/badge/Windows%20%26%20WinPE-7%20%7C%208%20%7C%208.1%20%7C%2010%20%7C%2011-059669?style=flat-square" alt="Windows and WinPE 7-11" />
  <img src="https://img.shields.io/badge/WinNTSetup%20%2B%20Boot--Only-Included-7c3aed?style=flat-square" alt="WinNTSetup and Boot-Only" />
  <img src="https://img.shields.io/badge/BCD%20Studio-EasyBCD%20%26%20BOOTICE-6d28d9?style=flat-square" alt="EasyBCD and BOOTICE BCD Studio" />
  <img src="https://img.shields.io/badge/Arch-x64%20%26%20x86-d97706?style=flat-square" alt="x64 and x86" />
  <img src="https://img.shields.io/badge/Dependencies-Zero%20(Stock%20Win32)-e11d48?style=flat-square" alt="Zero Dependencies" />
  <a href="https://github.com/testednation/BootDeck/actions"><img src="https://github.com/testednation/BootDeck/actions/workflows/release.yml/badge.svg" alt="CI Status" /></a>
</p>

<p align="center">
  <img src="screenshots/gui_tab0_easysetup.png" alt="BootDeck — Tab 1: Beginner Easy Setup Wizard (Auto ISO/WIM + Auto BIOS/UEFI)" />
</p>

---

## Highlights

- **Beginner Windows Setup ("Easy Setup") Wizard (`Tab 1`, Default Screen)** — drop or browse **any** Windows 7–11 `.ISO`, WinPE `.ISO` (`HBCD_PE`, `Sergei Strelec`, `Xemom1`, `XPE`, `ADK`), `.WIM`, or `.ESD`! Uses native `virtdisk.dll` ISO mounting + a **pure C++ ISO-9660/Joliet/UDF 1.02 reader fallback** to auto-detect WinPE vs Regular Windows editions, **automatically configures BIOS / UEFI** (including discovering and temporarily mounting hidden unlettered GPT EFI System Partitions!), and gives 1-click checkboxes for **Test Mode (`testsigning`)**, **No Integrity Checks (`nointegritychecks`)**, **Legacy F8 Menu**, **Detect HAL**, **Hypervisor Off**, **Kernel Debug**, **SOS Boot**, and **Boot Log**.
- **Colorful, Beginner-Friendly 6-Tab Deck UI with Rich Tooltips** — hover over **any** tab, button, dropdown, text field, or checkbox for plain-English beginner guidance, paired with a live 3-step checkmark wizard bar, **Green / Amber / Red traffic-light readiness dots**, and drag-and-drop ISO/WIM support.
- **Permanent WinPE 7–11 Disk Installer (`Tab 2`)** — turns **Hiren's BootCD PE (`HBCD_PE`)**, **Sergei Strelec (`SSTR`)**, **Xemom1 Universal WinPE (`W8PE/*.wim` + `PeSoft`)**, **Win10XPE / PhoenixPE**, **Gandalf**, **MediCat**, **Win7PE SE**, and **Microsoft ADK** into permanent flat-boot disk installations with zero kernel drivers (`WinPEPersistSvc.exe` x64/x86 embedded).
- **Full WinNTSetup-Style Windows 7–11 OS Installer + Boot-Only Repair (`Tab 3`)** — auto-reads every edition from `install.wim` / `install.esd`, supports **Install Boot Only (Skip WIM)** to install/repair UEFI & Legacy BIOS bootloaders for any existing `\Windows` drive, **CompactOS** (`XPRESS4K / 8K / 16K / LZX`), **VHD/VHDX OS Install**, **1-Click Beginner `unattend.xml`** (skip OOBE + local Admin account), **Windows 11 TPM 2.0 / Secure Boot / RAM / CPU & Microsoft Account (`BypassNRO`) bypasses**, **Offline Tweaks** (BitLocker off, Classic Win11 Context Menu, Show Extensions, Telemetry/Hibernation toggles), **Offline Drivers**, and **`$OEM$` folders**.
- **EasyBCD & BOOTICE Visual BCD Studio (`Tab 4`)** — ordered **Boot Menu Manager** (`Load Menu`, **Move Up / Down**, **Set Default**, **Clone Entry**, **Delete**, **Backup / Restore BCD** with `regf` verification), **1-Click Entry Creators** for **Windows OS**, **Flat-Boot WinPE**, **Native VHD/VHDX Boot** (`vhd=[host]\disk.vhdx`), and **WIM RAMDisk Boot** (`ramdisk=[host]\boot.wim,{ramdiskoptions}`), **Quick BOOTICE Toggles** (`Legacy F8 Menu`, `WinPE`, `NoIntegrity`, `TestSigning`, `DetectHAL`, `SafeBoot`, `Timeout`), **Live Motherboard UEFI NVRAM Inspector** (`BootOrder` / `Boot0000..BootFFFF` via stock `kernel32.dll`), plus **Native C++ `bcdboot`** and a **38-element BOOTICE Expert Editor**.
- **Complete Native C++17 GUI & CLI for ALL Boot & Disk Utilities (`Tabs 4–6`)** — implements **`bcdboot`**, **`bcdedit`** (with scratch **`regf` BCD hive synthesis**), **`diskpart` + VHD/VHDX manager** (`virtdisk.dll` + `IOCTL_DISK` + `fmifs.dll`), **`bootsect /nt60`**, **pure C++ UEFI FAT32 formatter (`mkfat32`)**, and **native `wimgapi.dll` WIM/ESD applier** — works even inside stripped WinPE images where `bcdboot.exe`, `bcdedit.exe`, `diskpart.exe`, `bootsect.exe`, and `dism.exe` do not exist.
- **Zero External Dependencies** — statically compiled C++17 importing **only 10 stock Windows DLLs** (`ADVAPI32`, `COMCTL32`, `comdlg32`, `GDI32`, `gdiplus`, `KERNEL32`, `msvcrt`, `ole32`, `SHELL32`, `USER32`), running natively from **Windows 7 SP1 through Windows 11**.

---

## 1. BootDeck GUI Tour (All 6 Color-Coded Tabs)

### Tab 1 — Easy Setup: Beginner Windows / WinPE Wizard *(Royal Blue — Default)*
Pick or drag-and-drop **any** Windows 7–11 `.ISO`, WinPE `.ISO` (`HBCD_PE`, `Strelec`, `Xemom1`, `ADK`), `.WIM`, or `.ESD`, pick your target drive (or **New VHDX**), toggle **Test Mode**, **No Integrity Checks**, **Legacy F8 Menu**, **Detect HAL**, **Hypervisor Off**, **Kernel Debug**, **SOS Boot**, or **Boot Log**, and click **Install Now ->**. BootDeck auto-detects WinPE vs Regular Windows and automatically configures BIOS/UEFI (including auto-mounting hidden GPT EFI System Partitions!):
![Tab 1: Beginner Easy Setup Wizard](screenshots/gui_tab0_easysetup.png)

### Tab 2 — WinPE Pro Persistent Installer *(Sky Blue)*
Advanced WinPE 7–11 WIM/ESD installer with granular FBWF, 27 boot-start storage drivers, embedded `WinPEPersistSvc.exe` (x64/x86), automatic ISO companion copy (`Programs`, `HBCD_PE`, `PeSoft`, `MInst`), and `X:\`/`Y:\` mapping:
![Tab 2: WinPE Pro Persistent Installer](screenshots/gui_tab1_winpe.png)

### Tab 3 — WinNTSetup OS Deployer + Boot-Only Mode *(Emerald Green / Amber)*
Deploy full Windows 7, 8, 8.1, 10, or 11 (`install.wim` / `install.esd`) OR click **Install Boot Only (Repair)** (or check **Boot Only (Skip WIM)**) to auto-detect an existing `\Windows` installation and install/repair UEFI & Legacy BIOS bootloaders without touching your OS files. Includes **live Green/Amber/Red readiness lights**, CompactOS compression, direct VHDX deployment, **Win11 TPM/SecureBoot/RAM/MSA bypasses**, **1-click Beginner `unattend.xml`**, classic context menu, offline drivers, and `$OEM$` support:
![Tab 3: WinNTSetup OS Deployer](screenshots/gui_tab2_winntsetup.png)

### Tab 4 — BCD Studio: EasyBCD & BOOTICE + Native `bcdboot` / `bcdedit` *(Violet / Indigo)*
Full visual BCD manager inspired by **EasyBCD** and **BOOTICE**: load any BCD store, reorder entries (**Up / Down**), **Set Default**, **Clone**, **Delete**, **Backup / Restore**, add **Windows OS**, **WinPE Disk**, **Native VHD/VHDX Boot** (`vhd=[host]\disk.vhdx`), or **WIM RAMDisk Boot** (`ramdisk=[host]\boot.wim,{ramdiskoptions}`), toggle **Legacy F8 Menu / WinPE / NoIntegrity / TestSigning / DetectHAL / SafeBoot**, inspect live **UEFI NVRAM** (`BootOrder` / `Boot####`), deploy UEFI/BIOS boot files via native **`bcdboot`**, or edit all 38 elements in the **BOOTICE Expert Editor**:
![Tab 4: BCD Studio](screenshots/gui_tab3_bcd.png)

### Tab 5 — DiskPart & VHD/VHDX Manager *(Amber)*
Inspect physical disks and volumes via Win32 IOCTLs, create/partition/format/mount/detach GPT (UEFI) or MBR (BIOS) VHDXs via `virtdisk.dll` + `fmifs.dll`, or run `diskpart` scripts with 1-click beginner presets:
![Tab 5: DiskPart & VHD Manager](screenshots/gui_tab4_diskpart.png)

### Tab 6 — BootSect, Pure C++ FAT32 & `wimgapi` Tools *(Rose / Amber / Emerald)*
Write authentic NT60 MBR/VBR boot sectors (`bootsect /nt60`), create strict UEFI 2.10 FAT32 ESP images (`mkfat32` with BPB, FSInfo, dual FATs & VFAT long filenames), and inspect or extract WIM/ESD images natively via `wimgapi.dll` (zero `dism.exe` needed):
![Tab 6: BootSect, FAT32 & WIM Tools](screenshots/gui_tab5_tools.png)

---

## 2. Live QEMU OVMF UEFI Verification & Cold-Reboot Proof

### A. Real Xemom1 Universal WinPE ISO (`W8PE/64.wim` — 157.8 MiB) on Pure C++ GPT + FAT32 + Scratch-Synthesized `regf` BCD
Deployed **`Windows_7_10PE_x86x64(EFI)_Universal_11.02.2017_by_Xemom1.iso`** (`748.7 MiB` multi-WIM archive: `64.wim` 157.8 MiB Win8 x64, `10.wim` 138.1 MiB Win10 x86, `86.wim` 113.1 MiB Win8 x86, `XM86.wim` 101.8 MiB Win7 x86 + `229 MB` `W8PE/PeSoft`) to a 1.3 GB GPT disk built **100% by our pure C++ GPT + pure C++ FAT32 + scratch-synthesized `regf` BCD engine** and verified across a full cold reboot in QEMU OVMF UEFI (`49s` Boot #1 -> `49s` Cold Reboot #2):

**UEFI Flat-Boot — Xemom1 `PECMD` Splash (`32s` directly off GPT hard disk):**
![Deployed Xemom1 WinPE UEFI Boot Splash](screenshots/qemu_xemom1_boot_splash.png)

**Boot #1 — Full Xemom1 Explorer Desktop (`49s`, Dism++, TrueImage 2017, WinNTSetup, Total Commander, Disk Director 12, `Fixed [X]` + `Fixed [Y]` mapped):**
![Deployed Xemom1 WinPE Boot #1 Live Desktop](screenshots/qemu_xemom1_desktop.png)

**Cold Reboot #2 — Clean 49s Reboot With `Found device y: Fixed [WinPEDisk]` & Boot #1 Desktop Files Persisting on NTFS:**
![Deployed Xemom1 WinPE Cold Reboot Verified](screenshots/qemu_xemom1_cold_reboot.png)

### B. Real Hiren's BootCD PE x64 v2.0.2 ISO (Windows 11 Build 22621 — 4.3 GB)
Deployed official **`HBCD_PE_x64_v2.0.2.iso`** (`4.24 GB` unpacked `boot.wim` + `2.6 GB` `Programs/` + `HBCD_PE/` + `HBCD_PE.ini` + `CustomDrivers/`) to a 9.0 GB GPT disk and verified 4-hive commit (`SOFTWARE`, `DEFAULT`, `NTUSER.DAT`, `SYSTEM`) across cold reboot (`162s`):

![Deployed HBCD_PE v2.0.2 Live Desktop and Start Menu](screenshots/qemu_hbcd_pe_desktop_startmenu.png)
![Deployed HBCD_PE v2.0.2 Cold Reboot Verified](screenshots/qemu_hbcd_pe_cold_reboot.png)

### C. Microsoft ADK WinPE 11 — 4-Layer Persistence Verified
![QEMU WinPE Cold-Reboot Persistence Verified](screenshots/qemu_winpe11_reboot_verified.png)

---

## 3. Built-In Native C++17 Boot & Disk Utility Architecture (Zero External EXEs)

| C++17 Module | Replaces | Capabilities |
|---|---|---|
| [`src/winnt_setup.h`](src/winnt_setup.h) | WinNTSetup | Full Windows 7–11 `install.wim`/`esd` deploy, **Install Boot Only (Skip WIM)** auto-detection & repair, CompactOS modes, VHDX OS install, beginner `unattend.xml` generator, Win11 TPM/SecureBoot/RAM/CPU/MSA bypasses, offline tweaks, `$OEM$`, drivers & traffic-light readiness checks. |
| [`src/bcd_utils.h`](src/bcd_utils.h) + [`src/regf_hive.h`](src/regf_hive.h) | EasyBCD, BOOTICE, `bcdboot.exe`, `bcdedit.exe` | Visual & CLI Boot Menu Manager (Up/Down/Default/Clone/Delete/Backup/Restore), byte-exact Microsoft binary **VHD/VHDX (`DeviceType=8`, `BlockIoType=6`)** & **WIM RAMDisk (`DeviceType=0`, `BlockIoType=3`)** encoders, 33-element expert editor, live **UEFI NVRAM** `BootOrder`/`Boot####` reader (`GetFirmwareEnvironmentVariableW`), UEFI/BIOS `bcdboot` with slim-ISO fallback, and scratch Windows `regf` BCD hive synthesis. |
| [`src/win_diskpart.h`](src/win_diskpart.h) | `diskpart.exe`, `format.com`, `dism.exe` | Dynamic stock `virtdisk.dll`, `IOCTL_DISK_CREATE_DISK` / `IOCTL_DISK_SET_DRIVE_LAYOUT_EX`, PnP volume discovery, dynamic free drive letter assignment, `fmifs.dll!FormatEx`, native `wimgapi.dll` WIM apply, and raw-image `diskpart` script runner. |
| [`src/gpt_mbr.h`](src/gpt_mbr.h) | `sgdisk`, `bootsect.exe`, `dd`, `truncate` | Pure C++ Protective MBR + Primary/Backup GPT with IEEE 802.3 CRC32, Legacy MBR table writer, and authentic 440-byte NT6 x86 LBA+CHS MBR bootstrap + VBR updater (`bootsect /nt60`). |
| [`src/fat32_fs.h`](src/fat32_fs.h) | `mkfs.vfat`, `mmd`, `mcopy` | Pure C++ UEFI 2.10 FAT32 formatter (BPB, FSInfo, dual FATs, ≥ 65,525 clusters) and VFAT Long-File-Name directory/file writer & reader. |
| [`src/winpe_persist_svc.cpp`](src/winpe_persist_svc.cpp) | Volatile WinPE RAMDisk | Embedded x64/x86 zero-driver daemon: PECMD singleton mutex, dynamic `X:\` & `Y:\` mapping, periodic/shutdown `RegReplaceKeyW` hive commits (4-hive on NT 10.0+; clean `SYSTEM` guard on NT 6.x). |

---

## 4. Universal WinPE 7–11 & Distro Compatibility Matrix

| WinPE / Windows Target | Arch | Storage & Boot Handling | Persistence & Shell Chaining |
|---|---|---|---|
| **Windows 7 PE (WinPE 3.x)** (`7600–7601`) | x64 & **x86** | Forces `msahci`, `iaStor`, `iaStorV`, `nvstor`, `pciide`, `atapi`, `disk`, `partmgr`, `volmgr` to `Start=0`. Auto-disables CompactOS. MBR BIOS for x86, UEFI+BIOS for x64. | Arch-matched `WinPEPersistSvc.exe`, preserves `PEShell.exe`/`PECMD` `CmdLine`, NT 6.x clean `SYSTEM` guard + `SOFTWARE`/`DEFAULT`/`HKCU` commits. |
| **Windows 8 / 8.1 PE (WinPE 4.0 / 5.x)** (`9200 / 9600`) | x64 & **x86** | `storahci`, `stornvme`, `UASPStor`, `msahci` `Start=0`; slim-WIM `System32\Boot\winload.efi` & ISO EFI fallback. | PECMD singleton mutex prevents recursion when `PECMD.INI` invokes `winpeshl.exe`; maps `W8PE\PeSoft` to `Y:\`. |
| **Windows 10 / 11 PE (ADK / HBCD / Strelec / Xemom1 / XPE)** | x64 & **x86** | 27 storage/VM drivers `Start=0`, optional CompactOS, auto-copies `HBCD_PE`, `Programs`, `SSTR\MInst`, `CustomDrivers`, `Apps`. | Full 4-hive atomic persistence (`SOFTWARE`, `DEFAULT`, `Users\Default\NTUSER.DAT`, `SYSTEM`) across cold reboots. |
| **Full Windows 7 / 8 / 8.1 / 10 / 11 OS (`WinNTSetup` Tab)** | x64 & **x86** | Direct NTFS, expandable VHDX, or **Install Boot Only (Repair)**, CompactOS `XPRESS4K–LZX`, native C++ UEFI/BIOS `bcdboot`. | Win11 TPM/SecureBoot/RAM/CPU + MSA `BypassNRO`, BitLocker off, Classic Menu, auto `unattend.xml`, offline drivers & `$OEM$`. |

---

## 5. Quick Start, CLI Reference & Building from Source

### Download Precompiled Binaries
Grab the latest portable ZIP or standalone executables from [GitHub Releases](https://github.com/testednation/BootDeck/releases/latest) (`BootDeck.exe` x64, `BootDeck32.exe` x86, `WinPEPersistSvc.exe` x64/x86, `bootdeck-linux`, and `SHA256SUMS.txt`).

### Beginner Quick Start (Windows GUI)
1. Run **`BootDeck.exe`** as Administrator.
2. Hover over any option for beginner tooltips, and watch the **Green / Amber / Red traffic dots**:
   - **Tab 1 (`WinPE Persistent`)**: Pick any WinPE `boot.wim` + target NTFS drive/VHDX -> click **Install & Patch WinPE to Disk**.
   - **Tab 2 (`WinNTSetup OS`)**: Pick Windows `install.wim`/`esd` -> choose Edition -> pick Boot + Install drives -> click **Setup Windows OS** — or click **Install Boot Only (Repair)** to rebuild UEFI/BIOS boot files for an existing `\Windows` installation without re-applying a WIM!
   - **Tab 3 (`BCD Studio`)**: Use EasyBCD & BOOTICE tools to load/reorder/clone/delete/backup/restore BCD entries, add VHDX or WIM RAMDisk boot entries, toggle Legacy F8 / SafeBoot / TestSigning / NoIntegrity / DetectHAL, inspect live **UEFI NVRAM**, or run `bcdboot`/`bcdedit`.
   - **Tabs 4–5**: Use the built-in visual GUIs for **`diskpart`**, **VHDX**, **`bootsect`**, **`mkfat32`**, and **`wimgapi`** anytime.

### CLI Subcommands (Windows & Linux)
```bash
# Inspect or patch WinPE 7-11
BootDeck.exe --inspect D:\HBCD_PE_x64\sources\boot.wim
BootDeck.exe --patch E:\
./bootdeck-linux --build-disk /path/to/boot.wim persistent_disk.img 2048

# EasyBCD & BOOTICE BCD Studio CLI (Windows & Linux)
BootDeck.exe --bcdedit /uefi-enum
BootDeck.exe --bcdedit /store W:\EFI\Microsoft\Boot\BCD /backup C:\BCD_Backup.bcd
BootDeck.exe --bcdedit /store W:\EFI\Microsoft\Boot\BCD /addvhd "Windows 11 To-Go" E: \Windows11.vhdx uefi
BootDeck.exe --bcdedit /store W:\EFI\Microsoft\Boot\BCD /addwim "HBCD PE Rescue" E: \sources\boot.wim \Boot\boot.sdi uefi
BootDeck.exe --bcdedit /store W:\EFI\Microsoft\Boot\BCD /moveup {guid}
BootDeck.exe --bcdedit /store W:\EFI\Microsoft\Boot\BCD /clone {default} "Windows 11 Safe Test"
BootDeck.exe --bcdedit /store W:\EFI\Microsoft\Boot\BCD /set {default} bootmenupolicy legacy

# Built-in C++ boot & disk utilities (zero external EXEs)
BootDeck.exe --bcdboot E:\Windows /s W: /f ALL
BootDeck.exe --bcdedit /store W:\EFI\Microsoft\Boot\BCD /enum all
BootDeck.exe --diskpart -c "list disk; list volume"
BootDeck.exe --bootsect /nt60 E: /mbr
BootDeck.exe --mkfat32 C:\esp_100mb.img 100 ESP
BootDeck.exe --apply-wim D:\sources\boot.wim 1 E:\

# Linux native C++ boot/disk utility subcommands
./bootdeck-linux --bcdedit /createstore /tmp/BCD
./bootdeck-linux --bcdboot /tmp/BCD <disk-guid> <esp-guid> <os-guid> UEFI "Persistent WinPE"
./bootdeck-linux --diskpart -c 'create vdisk file="/tmp/d.img" maximum=128; convert gpt; create partition efi size=64; format quick fs=fat32 label="ESP"; create partition primary; list disk'
./bootdeck-linux --mkfat32 /tmp/esp.img 100 ESP
./bootdeck-linux --bootsect /nt60 /tmp/d.img /mbr

# Capture all 5 BootDeck GUI tabs cleanly as PNGs
BootDeck.exe --shot-all C:\shots
```

### Build from Source
```bash
make all      # Compiles x64/x86 WinPEPersistSvc + 5-tab BootDeck Win32 GUI + Linux CLI, runs PE import audit & self-test
make dist     # Packages BootDeck portable ZIP, standalone EXEs, Linux binary, and SHA256SUMS.txt
```
