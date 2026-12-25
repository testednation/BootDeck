# WinPE & WinNT Disk Studio (WinPE 7-11 + WinNTSetup + Native C++ Boot/Disk Utils) - Build System
VERSION := 2.1.0

CXX64   := x86_64-w64-mingw32-g++
RC64    := x86_64-w64-mingw32-windres
DUMP64  := x86_64-w64-mingw32-objdump

CXX32   := i686-w64-mingw32-g++
RC32    := i686-w64-mingw32-windres
DUMP32  := i686-w64-mingw32-objdump

CXXLIN  := g++

# Target Windows 7 SP1 (0x0601) through Windows 11 for universal WinPE 7-11 support
WIN_COMMON := -std=c++17 -municode -mwindows -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
              -Wno-unknown-pragmas -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 -DWINVER=0x0601 \
              -O2 -s -fno-exceptions -fno-rtti -static -static-libgcc -static-libstdc++ \
              -Wl,--dynamicbase -Wl,--nxcompat

SVC_LIBS := -ladvapi32 -lshell32 -luser32 -lgdi32 -lkernel32
GUI_LIBS := -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -ladvapi32 -luser32 -lgdi32 -lgdiplus -ldwmapi -lkernel32

.PHONY: all clean audit test dist

all: build/WinPE11DiskPatcher.exe build/WinPE11DiskPatcher32.exe build/winpe11-patcher-linux audit test

build/obj-x64/app.res: res/app.rc res/app.manifest res/app.ico
	@mkdir -p build/obj-x64
	cd res && $(RC64) -i app.rc -o ../$@ -O coff

build/obj-x86/app.res: res/app.rc res/app.manifest res/app.ico
	@mkdir -p build/obj-x86
	cd res && $(RC32) -i app.rc -o ../$@ -O coff

build/WinPEPersistSvc.exe: src/winpe_persist_svc.cpp build/obj-x64/app.res
	@mkdir -p build
	$(CXX64) $(WIN_COMMON) -Wl,--high-entropy-va src/winpe_persist_svc.cpp build/obj-x64/app.res -o $@ $(SVC_LIBS)

build/WinPEPersistSvc32.exe: src/winpe_persist_svc.cpp build/obj-x86/app.res
	@mkdir -p build
	$(CXX32) $(WIN_COMMON) src/winpe_persist_svc.cpp build/obj-x86/app.res -o $@ $(SVC_LIBS)

src/embedded_persist_svc.h: build/WinPEPersistSvc.exe build/WinPEPersistSvc32.exe
	python3 -c 'd64=open("build/WinPEPersistSvc.exe","rb").read(); d32=open("build/WinPEPersistSvc32.exe","rb").read(); f=open("$@","w"); f.write("// Auto-generated x64 + x86 WinPEPersistSvc payloads\n#pragma once\n#include <stdint.h>\n#include <stddef.h>\n"); f.write("static const size_t kEmbeddedPersistSvcSize = %d;\nstatic const uint8_t kEmbeddedPersistSvcData[] = {\n" % len(d64)); [f.write("    "+", ".join("0x%02X"%b for b in d64[i:i+16])+",\n") for i in range(0,len(d64),16)]; f.write("};\n"); f.write("static const size_t kEmbeddedPersistSvc32Size = %d;\nstatic const uint8_t kEmbeddedPersistSvc32Data[] = {\n" % len(d32)); [f.write("    "+", ".join("0x%02X"%b for b in d32[i:i+16])+",\n") for i in range(0,len(d32),16)]; f.write("};\n")'

BOOT_HDRS := src/patcher_core.h src/wim_parser.h src/gpt_mbr.h src/fat32_fs.h src/regf_hive.h src/bcd_utils.h src/win_diskpart.h src/winnt_setup.h

build/WinPE11DiskPatcher.exe: src/gui_main.cpp src/win32_patcher.cpp $(BOOT_HDRS) src/embedded_persist_svc.h build/obj-x64/app.res
	@mkdir -p build
	$(CXX64) $(WIN_COMMON) -Wl,--high-entropy-va src/gui_main.cpp src/win32_patcher.cpp build/obj-x64/app.res -o build/WinPE11DiskPatcher-$(VERSION)-x64.exe $(GUI_LIBS)
	cp -f build/WinPE11DiskPatcher-$(VERSION)-x64.exe $@

build/WinPE11DiskPatcher32.exe: src/gui_main.cpp src/win32_patcher.cpp $(BOOT_HDRS) src/embedded_persist_svc.h build/obj-x86/app.res
	@mkdir -p build
	$(CXX32) $(WIN_COMMON) src/gui_main.cpp src/win32_patcher.cpp build/obj-x86/app.res -o build/WinPE11DiskPatcher-$(VERSION)-x86.exe $(GUI_LIBS)
	cp -f build/WinPE11DiskPatcher-$(VERSION)-x86.exe $@

build/winpe11-patcher-linux: src/linux_cli.cpp $(BOOT_HDRS) src/embedded_persist_svc.h
	@mkdir -p build
	$(CXXLIN) -std=c++17 -Wall -Wextra -Wno-unused-parameter -O2 src/linux_cli.cpp -lhivex -o $@

audit: build/WinPE11DiskPatcher.exe build/WinPE11DiskPatcher32.exe build/WinPEPersistSvc.exe build/WinPEPersistSvc32.exe
	@echo "=== PE Zero-Dependency Import Audit ==="
	@! $(DUMP64) -p build/WinPE11DiskPatcher.exe | grep -iE "DLL Name:.*(libgcc|libstdc|libwinpthread)"
	@! $(DUMP32) -p build/WinPE11DiskPatcher32.exe | grep -iE "DLL Name:.*(libgcc|libstdc|libwinpthread)"
	@! $(DUMP64) -p build/WinPEPersistSvc.exe | grep -iE "DLL Name:.*(libgcc|libstdc|libwinpthread)"
	@! $(DUMP32) -p build/WinPEPersistSvc32.exe | grep -iE "DLL Name:.*(libgcc|libstdc|libwinpthread)"
	@echo "[PASS] Zero non-Windows DLL dependencies across x64, x86, and WinPEPersistSvc (x64 + x86)."

test: build/winpe11-patcher-linux
	./build/winpe11-patcher-linux --self-test

dist: all
	@rm -rf build/dist && mkdir -p build/dist/WinPE11DiskPatcher-$(VERSION)
	cp build/WinPE11DiskPatcher.exe build/WinPE11DiskPatcher32.exe build/WinPEPersistSvc.exe build/WinPEPersistSvc32.exe README.md build/dist/WinPE11DiskPatcher-$(VERSION)/
	cp build/WinPE11DiskPatcher-$(VERSION)-x64.exe build/dist/
	cp build/WinPE11DiskPatcher-$(VERSION)-x86.exe build/dist/
	cp build/WinPEPersistSvc.exe build/dist/WinPEPersistSvc-$(VERSION)-x64.exe
	cp build/WinPEPersistSvc32.exe build/dist/WinPEPersistSvc-$(VERSION)-x86.exe
	cp build/winpe11-patcher-linux build/dist/winpe11-patcher-linux-$(VERSION)-x64
	cd build/dist/WinPE11DiskPatcher-$(VERSION) && zip -r9 ../WinPE11DiskPatcher-$(VERSION).zip .
	cd build/dist && sha256sum WinPE11DiskPatcher-$(VERSION).zip WinPE11DiskPatcher-$(VERSION)-x64.exe WinPE11DiskPatcher-$(VERSION)-x86.exe WinPEPersistSvc-$(VERSION)-x64.exe WinPEPersistSvc-$(VERSION)-x86.exe winpe11-patcher-linux-$(VERSION)-x64 > SHA256SUMS.txt
	cat build/dist/SHA256SUMS.txt

clean:
	rm -rf build
