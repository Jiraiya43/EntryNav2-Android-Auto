# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# entry-aad: wireless Android Auto for EntryNav2 (EntryEVO, Linux ARMv7 hard-float, glibc 2.15).
#
# ARM targets build in the docker image entrynav2-tc:4.7 (GCC 4.7.2 armhf) through toolchain/tc.sh, which mounts the
# project on /work and a copy of the car's system on /sysroot (read-only). From the repository root:
#   bash toolchain/tc.sh make <target>
#
#   all            what the car runs: entry-aad, aa-supervisor and hmiapp/libEntryAad.so (ARM)
#   dev-tools      evo-check and evo-capture, read-only diagnostics run by hand on the car (ARM, not installed)
#   test-arm-all   every ARM program tests/run_qemu.py runs (ARM)
#   test-host      the tests that run on the PC itself (host compiler, libdbus-1-dev, dbus, protoc, python3-protobuf)
#   check          what CI runs without a copy of the car's system: style, verify_core, verify_repo, test-host
#   clean          every build output

CXX       = arm-linux-gnueabihf-g++
SYSROOT  ?= /sysroot
ARCH      = -march=armv7-a -mfpu=neon -mfloat-abi=hard
CXXFLAGS ?= -std=gnu++0x -O2 -Wall -Wextra -fstack-protector $(ARCH) $(ARM_EXTRA_CXXFLAGS)
CPPFLAGS += -D_FORTIFY_SOURCE=2 -Iplatform -Icore -Icore/include
HDR_ROOT ?= /opt/hdr-armhf/usr
CPPFLAGS += -I$(HDR_ROOT)/include -I$(HDR_ROOT)/include/arm-linux-gnueabihf
CPPFLAGS += -I$(HDR_ROOT)/include/dbus-1.0 -I$(HDR_ROOT)/lib/arm-linux-gnueabihf/dbus-1.0/include

# HU libraries: sysroot paths, plus resolution of transitive dependencies at link time.
LIBDIRS        = -L$(SYSROOT)/usr/lib -L$(SYSROOT)/lib -L$(SYSROOT)/usr/local/lib
RPATHLINK      = -Wl,-rpath-link,$(SYSROOT)/usr/lib:$(SYSROOT)/lib:$(SYSROOT)/usr/local/lib
HARDEN_LDFLAGS = -Wl,-z,relro,-z,now
LDSHLIB        = -Wl,--allow-shlib-undefined $(LIBDIRS) $(RPATHLINK)

PLATFORM_SRC = platform/omap_dmabuf.cpp platform/evo_ilm.cpp platform/evo_video.cpp platform/evo_process.cpp
PLATFORM_OBJ = $(PLATFORM_SRC:.cpp=.o)
CORE_SRC = core/aa_session.cpp core/aa_channels.cpp core/aa_messages.cpp core/car_inbox.cpp core/aa_frame.cpp \
           core/aa_tls.cpp core/tcp_server.cpp core/sdr_builder.cpp core/wireless_setup.cpp core/crash_handler.cpp
CORE_OBJ = $(CORE_SRC:.cpp=.o)
# The cluster guidance (platform/kombi_*), in the service and in its tests.
KOMBI_SRC = platform/kombi_phone.cpp platform/kombi_display.cpp platform/kombi_someip.cpp platform/kombi_graph.cpp \
            platform/kombi_client.cpp platform/kombi_guide.cpp platform/kombi_nav.cpp platform/kombi_most.cpp \
            platform/kombi_most_layout.cpp platform/kombi_offer.cpp
KOMBI_OBJ = $(KOMBI_SRC:.cpp=.o)
# Android Auto over a USB cable: the kernel's usbfs, the accessory switch, the bridge to the session, the loop.
USB_SRC = platform/usb_devfs.cpp platform/usb_accessory.cpp platform/usb_bridge.cpp platform/usb_loop.cpp
USB_OBJ = $(USB_SRC:.cpp=.o)
DAEMON_SRC = platform/alps_spp.cpp platform/alps_spp_codec.cpp platform/evo_ap.cpp \
             platform/evo_ap_config.cpp platform/evo_spp_snapshot.cpp platform/evo_touch.cpp platform/evo_knob.cpp \
             platform/vmost_client.cpp platform/evo_control.cpp platform/evo_sdr_sensors.cpp platform/evo_mic.cpp \
             platform/car_audio.cpp platform/car_mic.cpp platform/evo_audio_out.cpp $(KOMBI_SRC) platform/evo_bmw_guidance.cpp \
             platform/evo_pill.cpp platform/peek_timing.cpp platform/wireless_loop.cpp platform/service_app.cpp \
             platform/main.cpp platform/wifi_link.cpp platform/car_vehicle.cpp $(USB_SRC)
DAEMON_OBJ = $(CORE_OBJ) $(DAEMON_SRC:.cpp=.o)
SUPERVISOR_OBJ = tools/aa_supervisor.o platform/evo_spp_snapshot.o platform/alps_spp.o platform/alps_spp_codec.o \
            platform/evo_ilm.o platform/evo_process.o platform/evo_ap.o platform/evo_ap_config.o platform/evo_wlan.o \
            platform/evo_reboot.o platform/vmost_client.o platform/usb_accessory.o platform/log_copy.o \
            platform/update_package.o platform/update_install.o platform/update_car.o
CHECK_OBJ = tools/evo_check.o platform/alps_spp.o platform/alps_spp_codec.o platform/evo_process.o
CAPTURE_OBJ = tools/evo_capture.o
ARM_OBJ = $(sort $(DAEMON_OBJ) $(PLATFORM_OBJ) $(SUPERVISOR_OBJ) $(CHECK_OBJ) $(CAPTURE_OBJ))
# The service's modules tests/test_wireless_lifecycle.cpp links around its fake Alps link and handshake.
LIFECYCLE_OBJ = $(PLATFORM_OBJ) platform/evo_touch.o platform/evo_knob.o platform/vmost_client.o platform/evo_control.o \
                platform/evo_mic.o platform/car_audio.o platform/car_mic.o platform/evo_audio_out.o platform/evo_pill.o $(KOMBI_OBJ) \
                platform/evo_bmw_guidance.o platform/peek_timing.o \
                platform/wifi_link.o platform/car_vehicle.o $(USB_OBJ)

VIDEO_LIBS = -l:libxsvideo.so.4 -l:libdrm_omap.so.1 -l:libdrm.so.2 -lpthread -lrt

.PHONY: all daemon hmiapp dev-tools check style clean verify_core verify_binary verify_wireless verify_repo package-local \
        test-host-sanitizers test-unit-sanitizers test-frame-host test-session-host test-kombi-core-host \
        test-host test-parsers test-spp-host test-kombi-host test-gps-host test-capture-host test-touch-live \
        test-arm-all test-pb-arm-build test-sdr-arm-build test-kombi-arm-build \
        test-session-silence-arm-build test-presentation-arm-build test-wireless-lifecycle-arm-build \
        test-gps-arm-build test-supervisor-arm-build test-hmiapp-arm-build test-spawn-arm-build test-lm-cli-arm-build \
        test-phone-arm-build test-usb-host test-usb-arm-build test-wifi-arm-build test-update-arm-build \
        test-audio-arm-build test-vehicle-arm-build
all: daemon aa-supervisor hmiapp

%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -MMD -MP -c $< -o $@

# The service announces the project's version to the phone as the head unit's software version; the supervisor
# compares it with the version of an update.
platform/main.o tools/aa_supervisor.o: CPPFLAGS += -DENTRY_AAD_VERSION='"$(strip $(shell cat VERSION))"'
platform/main.o tools/aa_supervisor.o: VERSION

daemon: entry-aad
entry-aad: $(DAEMON_OBJ) $(PLATFORM_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(HARDEN_LDFLAGS) $(LDSHLIB) $(VIDEO_LIBS) \
	    -l:libssl.so.1.0.0 -l:libcrypto.so.1.0.0 -l:libdbus-1.so.3 -ldl

aa-supervisor: $(SUPERVISOR_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(HARDEN_LDFLAGS) $(LDSHLIB) -l:libdbus-1.so.3 -l:libcrypto.so.1.0.0 -lpthread -lrt -ldl

# iDrive PluginApp (installed in /opt/hmi/data/ro/Plugins/EntryAad, loaded by HmiMain3D at boot). Its objects are
# position independent and hidden: HmiMain3D only looks up pluginAppInfo, the one symbol the library exports.
HMI_SRC = hmiapp/entry_aa_app.cpp hmiapp/bmw_framework.cpp hmiapp/app_log.cpp hmiapp/app_guards.cpp \
          hmiapp/service_link.cpp hmiapp/car_signals.cpp hmiapp/hold_machine.cpp hmiapp/idrive_coding.cpp \
          hmiapp/idrive_touch.cpp
HMI_OBJ = $(HMI_SRC:.cpp=.o)
HMI_LIBDIRS = -L$(SYSROOT)/opt/hmi/lib -Wl,-rpath-link,$(SYSROOT)/opt/hmi/lib
hmiapp: hmiapp/libEntryAad.so
$(HMI_OBJ): hmiapp/%.o: hmiapp/%.cpp
	$(CXX) $(CXXFLAGS) -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -MMD -MP -c $< -o $@
hmiapp/libEntryAad.so: $(HMI_OBJ)
	$(CXX) $(CXXFLAGS) -fPIC -shared -Wl,-soname,libEntryAad.so $^ -o $@ \
	    $(HARDEN_LDFLAGS) $(LDSHLIB) $(HMI_LIBDIRS) -l:libAppFramework.A.so -l:libCoreFramework.A.so -lpthread -lrt -ldl

# SDK-only strict link: the HMI supplies clock_gettime through librt, so resolve it for this throwaway link.
.PHONY: sdk-link-check
sdk-link-check: hmiapp/libEntryAad.so
	$(CXX) $(CXXFLAGS) -fPIC -shared -Wl,-z,defs $(HMI_OBJ) -o hmiapp/sdk-link-check.so \
	    $(LDSHLIB) $(HMI_LIBDIRS) -l:libAppFramework.A.so -l:libCoreFramework.A.so -lpthread -ldl -lrt
	arm-linux-gnueabihf-readelf --dyn-syms -W hmiapp/libEntryAad.so | \
	    awk '$$7 == "UND" && $$5 == "GLOBAL" { sub(/@.*/, "", $$8); print $$8 }' | sort > hmiapp/sdk-imports.txt
	arm-linux-gnueabihf-readelf --dyn-syms -W hmiapp/sdk-link-check.so | \
	    awk '$$7 == "UND" && $$5 == "GLOBAL" { sub(/@.*/, "", $$8); print $$8 }' | sort > hmiapp/sdk-checked-imports.txt
	diff -u hmiapp/sdk-imports.txt hmiapp/sdk-checked-imports.txt

# Read-only diagnostics, run by hand on the car; neither is part of a release.
dev-tools: evo-check evo-capture
evo-check: $(CHECK_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(HARDEN_LDFLAGS) $(LDSHLIB) -l:libdbus-1.so.3 -lpthread -lrt
# Passive SOME/IP recorder (tools/evo_capture.cpp: receive only, nothing sent).
evo-capture: $(CAPTURE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(HARDEN_LDFLAGS) $(LDSHLIB) -lrt

# Checks run on the PC. verify_binary and verify_wireless need the ARM programs and the copy of the car's system.
verify_repo:
	python3 tools/verify_repo.py
verify_core:
	python3 tools/verify_core.py
verify_binary:
	python3 tools/verify_binary.py
verify_wireless:
	python3 tools/verify_wireless.py

ARM_JOBS ?= 4
package-local:
	bash toolchain/tc.sh make -j$(ARM_JOBS) all
	$(MAKE) verify_binary verify_wireless
	python3 tools/package_release.py --unsigned

# Style tools: on the PATH, or in STYLE_TOOLS (a folder holding clang-format and ruff, e.g. a virtual environment's bin).
STYLE_TOOLS ?=
RUFF ?= $(if $(STYLE_TOOLS),$(STYLE_TOOLS)/ruff,ruff)
SHELLCHECK ?= shellcheck
style:
	python3 tools/format_sources.py --check $(if $(STYLE_TOOLS),--tools $(STYLE_TOOLS))
	$(RUFF) check .
	$(SHELLCHECK) -s sh -S style .githooks/pre-push
	$(SHELLCHECK) -S style toolchain/tc.sh
	$(SHELLCHECK) -s sh -S style toolchain/make-sdk-stubs.sh
check: style verify_core verify_repo test-host

# ---- tests on the PC ------------------------------------------------------------------------------------------------
include tests/host.mk

.PHONY: test-media-arm-build
test-media-arm-build:
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_media_recall.cpp platform/evo_knob.cpp platform/vmost_client.cpp \
	    -o tests/test-media-recall-arm $(LDSHLIB) -lpthread -ldl -lrt

# ---- ARM tests, run on the PC under QEMU with the car's libraries (tests/run_qemu.py) --------------------------------
# test-spawn-attr-arm checks how the app starts the service from HmiMain3D with the HU's own glibc 2.15.
test-arm-all: dev-tools test-pb-arm-build test-sdr-arm-build test-kombi-arm-build test-session-silence-arm-build test-media-arm-build \
              test-presentation-arm-build test-wireless-lifecycle-arm-build test-gps-arm-build test-supervisor-arm-build \
              test-hmiapp-arm-build test-spawn-arm-build test-lm-cli-arm-build test-phone-arm-build \
              test-usb-arm-build test-wifi-arm-build test-update-arm-build test-audio-arm-build test-vehicle-arm-build

# The stand-in vMOST library (tests/fake_vmostclient.c) for the ARM tests that load it: input and evo-reboot.
tests/fake-vmostclient-arm.so: tests/fake_vmostclient.c
	arm-linux-gnueabihf-gcc $(ARCH) -std=c99 -Wall -Wextra -Werror -shared -fPIC $< -o $@

# The update from a USB stick with the car's libcrypto (OpenSSL 1.0.1): signatures, the engine, the menu's button.
test-update-arm-build: tests/fake-vmostclient-arm.so
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_update_package.cpp platform/update_package.cpp \
	    -o tests/test-update-package-arm $(LDSHLIB) -l:libcrypto.so.1.0.0 -ldl -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_update_install.cpp $(UPDATE_SRC) \
	    -o tests/test-update-install-arm $(LDSHLIB) -l:libcrypto.so.1.0.0 -ldl -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_update_flow.cpp -o tests/test-update-flow-arm $(LDSHLIB)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_evo_reboot.cpp platform/evo_reboot.cpp platform/vmost_client.cpp \
	    -o tests/test-evo-reboot-arm $(LDSHLIB) -ldl -lrt

# Sound through Android Auto: the car's routes, and the outputs on a stand-in libasound (tests/fake_libasound.c).
tests/fake-libasound-arm.so: tests/fake_libasound.c
	arm-linux-gnueabihf-gcc $(ARCH) -std=c99 -Wall -Wextra -Werror -shared -fPIC -Wl,-soname,libasound.so.2 $< -o $@
test-audio-arm-build: tests/fake-libasound-arm.so
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_audio_routes.cpp -o tests/test-audio-routes-arm $(LDSHLIB)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_played_acks.cpp -o tests/test-played-acks-arm $(LDSHLIB)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_car_audio.cpp platform/car_audio.cpp platform/evo_audio_out.cpp \
	    -o tests/test-car-audio-arm $(LDSHLIB) -lpthread -ldl -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_car_mic.cpp platform/car_mic.cpp -o tests/test-car-mic-arm $(LDSHLIB) \
	    -lpthread -lrt

test-pb-arm-build:
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_pb.cpp -o tests/test-pb-arm $(LDSHLIB) -lrt

test-spawn-arm-build:
	$(CXX) $(CXXFLAGS) tests/test_spawn_attr.cpp -o tests/test-spawn-attr-arm $(LDSHLIB)

test-hmiapp-arm-build: hmiapp/libEntryAad.so
	$(CXX) $(CXXFLAGS) tests/test_hmiapp_load.cpp -o tests/test-hmiapp-load-arm $(LDSHLIB) $(HMI_LIBDIRS) -ldl
	$(CXX) $(CXXFLAGS) tests/test_hold_machine.cpp hmiapp/hold_machine.cpp -o tests/test-hold-machine-arm $(LDSHLIB)

# LD_PRELOAD stub for the car's own LayerManagerControl (tests/test_real_lm_cli.py).
test-lm-cli-arm-build:
	arm-linux-gnueabihf-gcc $(ARCH) -std=c99 -Wall -Wextra -shared -fPIC tests/lm_cli_stub.c -o tests/lm-cli-stub.so

test-gps-arm-build:
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_evo_gps.cpp -o tests/test-evo-gps-arm $(LDSHLIB) -lrt

# The car's wheel speed and engine type (Vehicle 0x05.00) read on a fake vMOST connection.
test-vehicle-arm-build:
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_car_vehicle.cpp platform/car_vehicle.cpp platform/vmost_client.cpp \
	    -o tests/test-car-vehicle-arm $(LDSHLIB) -lpthread -ldl -lrt

test-supervisor-arm-build:
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_spp_snapshot.cpp platform/evo_spp_snapshot.cpp -o tests/test-spp-snapshot-arm $(LDSHLIB)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_evo_elf.cpp -o tests/test-evo-elf-arm $(LDSHLIB)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -DENTRY_AAD_VERSION='"test"' tests/test_supervisor.cpp platform/alps_spp_codec.cpp platform/usb_accessory.cpp \
	    platform/log_copy.cpp -o tests/test-supervisor-arm $(LDSHLIB) -lrt

test-usb-arm-build: $(USB_OBJ) core/aa_frame.o
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_usb_accessory.cpp platform/usb_accessory.o -o tests/test-usb-accessory-arm \
	    $(LDSHLIB)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_usb_bridge.cpp platform/usb_bridge.o core/aa_frame.o \
	    -o tests/test-usb-bridge-arm $(LDSHLIB) -lpthread -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_usb_loop.cpp platform/usb_loop.o platform/usb_bridge.o \
	    platform/usb_accessory.o platform/usb_devfs.o core/aa_frame.o -o tests/test-usb-loop-arm $(LDSHLIB) -lpthread -lrt

test-wifi-arm-build: platform/wifi_link.o
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_wifi_link.cpp platform/wifi_link.o -o tests/test-wifi-link-arm \
	    $(LDSHLIB) -lpthread -lrt

test-kombi-arm-build: $(KOMBI_OBJ) core/tcp_server.o core/car_inbox.o
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_kombi_phone.cpp platform/kombi_phone.o -o tests/test-kombi-phone-arm $(LDSHLIB)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_kombi_display.cpp platform/kombi_display.o platform/kombi_phone.o \
	    -o tests/test-kombi-display-arm $(LDSHLIB)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_kombi_graph.cpp platform/kombi_graph.o platform/kombi_someip.o \
	    -o tests/test-kombi-graph-arm $(LDSHLIB)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_kombi_guide.cpp $(KOMBI_OBJ) -o tests/test-kombi-guide-arm $(LDSHLIB) -lpthread -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_kombi_client.cpp $(KOMBI_OBJ) -o tests/test-kombi-client-arm $(LDSHLIB) -lpthread -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_kombi_nav.cpp $(KOMBI_OBJ) -o tests/test-kombi-nav-arm $(LDSHLIB) -lpthread -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_kombi_golden.cpp $(KOMBI_OBJ) -o tests/test-kombi-golden-arm $(LDSHLIB) -lpthread -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_kombi_most.cpp $(KOMBI_OBJ) -o tests/test-kombi-most-arm $(LDSHLIB) -lpthread -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_kombi_offer.cpp $(KOMBI_OBJ) -o tests/test-kombi-offer-arm $(LDSHLIB) -lpthread -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_no_inherit.cpp core/tcp_server.o core/car_inbox.o $(KOMBI_OBJ) \
	    -o tests/test-no-inherit-arm $(LDSHLIB) -lpthread -lrt

test-sdr-arm-build:
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_sdr_g20.cpp core/sdr_builder.cpp platform/evo_sdr_sensors.cpp -o tests/test-sdr-g20-arm $(LDSHLIB)

# A fake phone against the session (the car's libssl on both sides) and against the Bluetooth handshake.
test-phone-arm-build: $(CORE_OBJ)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_session_phone.cpp $(filter-out core/wireless_setup.o core/tcp_server.o,$(CORE_OBJ)) \
	    -o tests/test-session-phone-arm $(LDSHLIB) -lpthread -lrt -l:libssl.so.1.0.0 -l:libcrypto.so.1.0.0 -ldl
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_wireless_phone.cpp core/wireless_setup.o -o tests/test-wireless-phone-arm \
	    $(LDSHLIB) -lpthread -lrt

test-session-silence-arm-build: $(CORE_OBJ)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -ffunction-sections -fdata-sections tests/test_session_silence.cpp \
	    $(filter-out core/wireless_setup.o,$(CORE_OBJ)) \
	    -Wl,--gc-sections -o tests/test-session-silence-arm $(LDSHLIB) -lpthread -lrt -l:libssl.so.1.0.0 -l:libcrypto.so.1.0.0 -ldl

test-presentation-arm-build: tests/fake-vmostclient-arm.so
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_video_presentation.cpp platform/evo_video.cpp -o tests/test-video-presentation-arm $(LDSHLIB) -lpthread -lrt
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) tests/test_evo_input.cpp platform/evo_touch.cpp platform/evo_knob.cpp platform/vmost_client.cpp \
	    -o tests/test-evo-input-arm $(LDSHLIB) -lpthread -ldl -lrt

# service_app and wireless_loop are compiled here in sections: what the test never calls (the SPP refresh) drops out.
test-wireless-lifecycle-arm-build: $(CORE_OBJ) $(LIFECYCLE_OBJ)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -ffunction-sections -fdata-sections tests/test_wireless_lifecycle.cpp \
	    platform/service_app.cpp platform/wireless_loop.cpp $(filter-out core/wireless_setup.o,$(CORE_OBJ)) $(LIFECYCLE_OBJ) \
	    -Wl,--gc-sections -o tests/test-wireless-lifecycle-arm $(LDSHLIB) $(VIDEO_LIBS) -l:libssl.so.1.0.0 -l:libcrypto.so.1.0.0 -l:libdbus-1.so.3 -ldl

clean:
	rm -rf tests/build-host
	rm -f $(ARM_OBJ) $(ARM_OBJ:.o=.d) $(HMI_OBJ) $(HMI_OBJ:.o=.d) entry-aad aa-supervisor evo-check evo-capture \
	    hmiapp/libEntryAad.so hmiapp/EntryAad_ALL_Texts.zip hmiapp/EntryAad_ALL_Images.zip \
	    tests/test-* tests/evo-check-host tests/*.so

-include $(ARM_OBJ:.o=.d) $(HMI_OBJ:.o=.d)
