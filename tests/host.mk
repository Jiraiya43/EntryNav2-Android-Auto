# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Host checks share objects only within the same mode and compiler flag set.

HOST_CXX ?= g++
HOST_CC ?= gcc
HOST_CACHE ?=
HOST_FLAGS = -std=c++11 -O1 -g -Wall -Wextra -Werror -Iplatform -Icore -pthread
HOST_MODE ?= normal
HOST_BUILD := tests/build-host/$(HOST_MODE)
HOST_DBUS_CFLAGS = $(shell pkg-config --cflags dbus-1)
HOST_DBUS_LIBS = $(shell pkg-config --libs dbus-1)

HOST_CPPFLAGS_dbus = $(HOST_DBUS_CFLAGS)
HOST_CPPFLAGS_core = -Icore/include
# The head unit TLS 1.2 client method is deprecated in the host's OpenSSL 3.
HOST_CPPFLAGS_ssl = -Wno-deprecated-declarations
HOST_CPPFLAGS_session = $(HOST_CPPFLAGS_core) $(HOST_CPPFLAGS_ssl)
HOST_CPPFLAGS_version = -DENTRY_AAD_VERSION='"test"'
HOST_VARIANTS = base dbus core ssl session version

SESSION_SRC = $(filter-out core/wireless_setup.cpp core/tcp_server.cpp,$(CORE_SRC))
UPDATE_SRC = platform/update_install.cpp platform/update_package.cpp platform/log_copy.cpp
SPP_FIXTURE_LIB = $(HOME)/entrynav2/rootfs/opt/app/usr/BTMedia/evolution/stack/lib/libevo_btappl.so

.PHONY: host-force test-host test-host-sanitizers test-unit-sanitizers test-frame-host test-session-host \
        test-parsers test-spp-host test-media-host test-kombi-core-host test-kombi-host test-usb-host \
        test-gps-host test-capture-host test-touch-live
host-force:

host_quote = '$(subst ','"'"',$(1))'
$(HOST_BUILD)/config: host-force
	@mkdir -p $(@D)
	@printf '%s\n' $(call host_quote,$(HOST_CXX)) $(call host_quote,$(HOST_CC)) \
	    $(call host_quote,$(HOST_FLAGS)) \
	    $(foreach variant,$(HOST_VARIANTS),$(call host_quote,$(HOST_CPPFLAGS_$(variant)))) \
	    $(call host_quote,$(HOST_DBUS_LIBS)) > $@.tmp
	@$(HOST_CXX) --version >> $@.tmp
	@$(HOST_CC) --version >> $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
	@rm -f $@.tmp

define host-object-rule
$(HOST_BUILD)/obj/$(1)/%.o: %.cpp Makefile tests/host.mk $(HOST_BUILD)/config
	@mkdir -p $$(@D)
	$$(HOST_CACHE) $$(HOST_CXX) $$(HOST_FLAGS) $$(HOST_CPPFLAGS_$(1)) -MMD -MP -c $$< -o $$@
endef
$(foreach variant,$(HOST_VARIANTS),$(eval $(call host-object-rule,$(variant))))

host-objects = $(addprefix $(HOST_BUILD)/obj/$(or $(2),base)/,$(1:.cpp=.o))

# Arguments: executable, sources, compile flag set, link libraries.
define host-program
HOST_OBJECTS += $(call host-objects,$(2),$(3))
$(HOST_BUILD)/$(1): $(call host-objects,$(2),$(3)) Makefile tests/host.mk
	$$(HOST_CXX) $$(HOST_FLAGS) $$(filter %.o,$$^) $(4) -o $$@
endef
host-test = $(call host-program,test-$(1),tests/test_$(subst -,_,$(1)).cpp $(2),$(3),$(4))

$(eval $(call host-program,evo-check-host,tools/evo_check.cpp platform/alps_spp.cpp platform/alps_spp_codec.cpp \
        platform/evo_process.cpp,dbus,$$(HOST_DBUS_LIBS)))
$(eval $(call host-program,test-evo-capture,tools/evo_capture.cpp))
$(eval $(call host-test,aa-frame,core/aa_frame.cpp))
$(eval $(call host-test,played-acks))
$(eval $(call host-test,session-phone,$(SESSION_SRC),session,-lssl -lcrypto))
$(eval $(call host-test,parsers,platform/alps_spp_codec.cpp platform/evo_ap_config.cpp))
$(eval $(call host-test,alps-spp,platform/alps_spp.cpp platform/alps_spp_codec.cpp platform/evo_process.cpp,dbus,$$(HOST_DBUS_LIBS)))
$(eval $(call host-test,media-recall,platform/evo_knob.cpp platform/vmost_client.cpp,,-ldl))
$(eval $(call host-test,kombi-phone,platform/kombi_phone.cpp))
$(eval $(call host-test,kombi-display,platform/kombi_display.cpp platform/kombi_phone.cpp))
$(eval $(call host-test,kombi-graph,platform/kombi_graph.cpp platform/kombi_someip.cpp))
$(foreach test,guide client nav golden most offer,$(eval $(call host-test,kombi-$(test),$(KOMBI_SRC))))
$(eval $(call host-test,bmw-guidance,platform/evo_bmw_guidance.cpp,dbus,$$(HOST_DBUS_LIBS)))
$(eval $(call host-test,usb-accessory,platform/usb_accessory.cpp))
$(eval $(call host-test,usb-bridge,platform/usb_bridge.cpp core/aa_frame.cpp))
$(eval $(call host-test,usb-loop,platform/usb_loop.cpp platform/usb_bridge.cpp platform/usb_accessory.cpp \
        platform/usb_devfs.cpp core/aa_frame.cpp))
$(eval $(call host-test,evo-gps))
$(eval $(call host-test,evo-touch-live,platform/evo_touch.cpp))
$(eval $(call host-test,evo-elf))
$(eval $(call host-test,spp-snapshot,platform/evo_spp_snapshot.cpp))
$(eval $(call host-test,supervisor,platform/alps_spp_codec.cpp platform/usb_accessory.cpp platform/log_copy.cpp,version))
$(eval $(call host-test,evo-ilm,platform/evo_ilm.cpp platform/evo_process.cpp))
$(eval $(call host-test,video-presentation,platform/evo_video.cpp))
$(eval $(call host-test,evo-input,platform/evo_touch.cpp platform/evo_knob.cpp platform/vmost_client.cpp,,-ldl))
$(eval $(call host-test,car-vehicle,platform/car_vehicle.cpp platform/vmost_client.cpp,,-ldl))
$(eval $(call host-test,evo-control,platform/evo_control.cpp))
$(eval $(call host-test,peek-timing,platform/peek_timing.cpp))
$(eval $(call host-test,volume-state))
$(eval $(call host-test,sdr-g20,core/sdr_builder.cpp platform/evo_sdr_sensors.cpp,core))
$(eval $(call host-test,evo-sdr,core/sdr_builder.cpp platform/evo_sdr_sensors.cpp,core))
$(eval $(call host-test,evo-wlan,platform/evo_wlan.cpp platform/vmost_client.cpp,,-ldl))
$(eval $(call host-test,evo-reboot,platform/evo_reboot.cpp platform/vmost_client.cpp,,-ldl))
$(eval $(call host-test,evo-mic,platform/evo_mic.cpp platform/car_mic.cpp,,-ldl))
$(eval $(call host-test,car-mic,platform/car_mic.cpp))
$(eval $(call host-test,audio-routes))
$(eval $(call host-test,car-audio,platform/car_audio.cpp platform/evo_audio_out.cpp,,-ldl))
$(eval $(call host-test,spawn-attr))
$(eval $(call host-test,popup-peek))
$(eval $(call host-test,hold-machine,hmiapp/hold_machine.cpp))
$(eval $(call host-test,child-reaper))
$(eval $(call host-test,idrive-touch,hmiapp/idrive_touch.cpp))
$(eval $(call host-test,vtable-check))
$(eval $(call host-test,posted-task))
$(eval $(call host-test,pending-restart))
$(eval $(call host-test,guard-file))
$(eval $(call host-test,phone-audio-recall))
$(eval $(call host-test,log-profile))
$(eval $(call host-test,kept-log))
$(eval $(call host-test,log-copy,platform/log_copy.cpp))
$(eval $(call host-test,update-package,platform/update_package.cpp,ssl,-lcrypto))
$(eval $(call host-test,update-install,$(UPDATE_SRC),ssl,-lcrypto))
$(eval $(call host-test,update-flow))
$(eval $(call host-test,pb))
$(eval $(call host-test,volume-pill))
$(eval $(call host-test,aa-messages,core/aa_messages.cpp))
$(eval $(call host-test,tcp-server,core/tcp_server.cpp))
$(eval $(call host-test,no-inherit,core/tcp_server.cpp core/car_inbox.cpp $(KOMBI_SRC)))
$(eval $(call host-test,wifi-link,platform/wifi_link.cpp))
$(eval $(call host-test,wireless-phone,core/wireless_setup.cpp))
$(eval $(call host-test,wireless-listen,core/wireless_setup.cpp))
$(eval $(call host-test,crash-handler,core/crash_handler.cpp))
$(eval $(call host-test,fd-hygiene,platform/evo_process.cpp))
$(eval $(call host-test,security-fs))

# Fake libraries remain uninstrumented, as in the original sanitizer suite.
define host-fixture
HOST_OBJECTS += $(HOST_BUILD)/obj/$(1).o
$(HOST_BUILD)/obj/$(1).o: $(2) Makefile tests/host.mk $(HOST_BUILD)/config
	@mkdir -p $$(@D)
	$$(HOST_CACHE) $$(HOST_CC) -std=c99 -Wall -Wextra -Werror -fPIC $(3) -MMD -MP -c $$< -o $$@
$(HOST_BUILD)/$(1).so: $(HOST_BUILD)/obj/$(1).o
	$$(HOST_CC) -shared $$< $(4) -o $$@
endef
$(eval $(call host-fixture,fake-vmostclient,tests/fake_vmostclient.c))
$(eval $(call host-fixture,fake-vmostclient-nosym,tests/fake_vmostclient.c,-DFAKE_VMOST_NO_CONNECTED))
comma := ,
$(eval $(call host-fixture,fake-libasound,tests/fake_libasound.c,-pthread,-Wl$(comma)-soname$(comma)libasound.so.2 -pthread))

-include $(sort $(HOST_OBJECTS:.o=.d))

host-bin = $(HOST_BUILD)/test-$(1)
host-fake = $(abspath $(HOST_BUILD)/$(1).so)
HOST_RUN_session-phone = $< tests/fixtures/session_phone.golden
HOST_RUN_evo-capture = $< --selftest
HOST_RUN_alps-spp = env -u XDG_RUNTIME_DIR dbus-run-session -- sh -c \
    'DBUS_SYSTEM_BUS_ADDRESS="$$DBUS_SESSION_BUS_ADDRESS" ENTRY_AAD_TEST_BUS=1 ENTRY_AAD_DIAGNOSTIC=$(HOST_BUILD)/evo-check-host $<'
HOST_RUN_bmw-guidance = env -u XDG_RUNTIME_DIR dbus-run-session -- $<
HOST_RUN_evo-ilm = ENTRY_AAD_DIAGNOSTIC=$(HOST_BUILD)/evo-check-host $<
HOST_RUN_spp-snapshot = if [ -f "$(SPP_FIXTURE_LIB)" ]; then ENTRY_AAD_FIXTURE_LIB="$(SPP_FIXTURE_LIB)" $<; \
    else echo "SKIP test-spp-snapshot: no copy of the car system"; fi
HOST_RUN_evo-elf = $(if $(filter normal,$(HOST_MODE)),\
    if [ -f "$(SPP_FIXTURE_LIB)" ]; then ENTRY_AAD_FIXTURE_LIB="$(SPP_FIXTURE_LIB)" $<; else $<; fi,$<)
HOST_RUN_evo-input = $< $(call host-fake,fake-vmostclient)
HOST_RUN_evo-reboot = $< $(call host-fake,fake-vmostclient)
HOST_RUN_evo-wlan = $< $(call host-fake,fake-vmostclient) $(call host-fake,fake-vmostclient-nosym)
HOST_RUN_evo-mic = $< $(call host-fake,fake-libasound)
HOST_RUN_car-audio = $< $(call host-fake,fake-libasound)
HOST_RUN_wireless-phone = $< tests/fixtures/wireless_phone.golden

define host-run
.PHONY: run-host-$(1)
run-host-$(1): $(call host-bin,$(1)) $(2)
	$$(if $$(HOST_RUN_$(1)),$$(HOST_RUN_$(1)),$$<)
	@echo "HOST-CHECK $(1)"
endef

HOST_UNITS = evo-elf evo-input evo-control peek-timing volume-state volume-pill sdr-g20 evo-sdr spawn-attr popup-peek \
             hold-machine child-reaper idrive-touch vtable-check posted-task pending-restart guard-file \
             phone-audio-recall log-profile kept-log log-copy update-package update-install update-flow pb aa-messages \
             tcp-server wifi-link wireless-phone wireless-listen crash-handler fd-hygiene security-fs evo-reboot \
             car-vehicle audio-routes
HOST_ONLY_UNITS = spp-snapshot supervisor evo-ilm video-presentation evo-wlan evo-mic no-inherit car-mic car-audio
HOST_KOMBI_UNITS = kombi-phone kombi-display kombi-graph kombi-guide kombi-client kombi-nav kombi-golden kombi-most \
                   kombi-offer
HOST_USB_UNITS = usb-accessory usb-bridge usb-loop
HOST_RUNS = $(HOST_UNITS) $(HOST_ONLY_UNITS) $(HOST_KOMBI_UNITS) $(HOST_USB_UNITS) \
            aa-frame played-acks session-phone parsers alps-spp bmw-guidance media-recall evo-gps evo-capture evo-touch-live

HOST_PREREQS_alps-spp = $(HOST_BUILD)/evo-check-host
HOST_PREREQS_evo-ilm = $(HOST_BUILD)/evo-check-host
HOST_PREREQS_evo-input = $(HOST_BUILD)/fake-vmostclient.so
HOST_PREREQS_evo-reboot = $(HOST_BUILD)/fake-vmostclient.so
HOST_PREREQS_evo-wlan = $(HOST_BUILD)/fake-vmostclient.so $(HOST_BUILD)/fake-vmostclient-nosym.so
HOST_PREREQS_evo-mic = $(HOST_BUILD)/fake-libasound.so
HOST_PREREQS_car-audio = $(HOST_BUILD)/fake-libasound.so
$(foreach test,$(HOST_RUNS),$(eval $(call host-run,$(test),$(HOST_PREREQS_$(test)))))

test-frame-host: run-host-aa-frame run-host-played-acks
test-session-host: run-host-session-phone
test-parsers: run-host-parsers
test-spp-host: run-host-alps-spp
test-media-host: run-host-media-recall
test-kombi-core-host: $(addprefix run-host-,$(HOST_KOMBI_UNITS))
test-kombi-host: test-kombi-core-host run-host-bmw-guidance
test-usb-host: $(addprefix run-host-,$(HOST_USB_UNITS))
test-gps-host: run-host-evo-gps
	python3 tests/test_gps_wire_oracle.py --host $(HOST_BUILD)/test-evo-gps
	@echo "HOST-CHECK gps-wire-oracle"
test-capture-host: run-host-evo-capture
# Root only (AF_PACKET): sudo make test-touch-live. Loopback traffic only.
test-touch-live: run-host-evo-touch-live

.PHONY: run-host-idrive-lookups run-host-update-release run-host-docs run-host-rhmi-ids
run-host-idrive-lookups:
	python3 tests/test_idrive_lookups.py
	@echo "HOST-CHECK idrive-lookups"
run-host-update-release: $(call host-bin,update-package)
	python3 tests/test_update_release.py $<
	@echo "HOST-CHECK update-release"
run-host-docs:
	python3 tests/test_docs.py
	@echo "HOST-CHECK docs"
run-host-rhmi-ids:
	python3 tests/test_rhmi_ids.py
	@echo "HOST-CHECK rhmi-ids"

test-host: test-parsers test-spp-host test-kombi-host test-gps-host test-capture-host test-usb-host test-media-host \
           test-frame-host test-session-host $(addprefix run-host-,$(HOST_UNITS) $(HOST_ONLY_UNITS)) \
           run-host-idrive-lookups run-host-update-release run-host-docs run-host-rhmi-ids

# Non-PIE binaries avoid GCC ASan startup collisions without disabling ASLR.
test-host-sanitizers:
	+ASAN_OPTIONS=detect_leaks=1:allow_user_segv_handler=1 $(MAKE) HOST_MODE=sanitized \
	    test-frame-host test-session-host test-parsers test-usb-host test-capture-host test-media-host \
	    test-kombi-core-host test-unit-sanitizers \
	    HOST_FLAGS="$(HOST_FLAGS) -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie"

test-unit-sanitizers: $(addprefix run-host-,$(HOST_UNITS) evo-gps)
