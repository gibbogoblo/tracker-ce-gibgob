# Polyend Community Edition Synth Plugin SDK (.psyn) Makefile
# Builds standalone relocatable SD-card synth plugins (/Synths/*.psyn)

SDK_DIR       := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
REPO_ROOT     := $(abspath $(SDK_DIR)/..)

ifneq ($(wildcard $(REPO_ROOT)/agt/10.3/bin/arm-none-eabi-g++),)
  TOOLCHAIN   ?= $(REPO_ROOT)/agt/10.3/bin/arm-none-eabi-
else ifneq ($(wildcard $(REPO_ROOT)/../tracker-ce/agt/10.3/bin/arm-none-eabi-g++),)
  TOOLCHAIN   ?= $(REPO_ROOT)/../tracker-ce/agt/10.3/bin/arm-none-eabi-
else
  TOOLCHAIN   ?= arm-none-eabi-
endif

CXX           := $(TOOLCHAIN)g++
PYTHON        ?= python3
BUILD_DIR     ?= $(SDK_DIR)/build

CXXFLAGS      := -std=c++20 -includecstdint -felide-constructors -Wno-psabi \
                 -fno-exceptions -fno-rtti -fno-use-cxa-atexit -fno-threadsafe-statics \
                 -fcheck-new -Wall -Wextra -fno-builtin -fno-common \
                 -ffunction-sections -fdata-sections -ffreestanding \
                 -fsingle-precision-constant -ffast-math -O3 -DNDEBUG \
                 -mcpu=cortex-m7 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 \
                 -mfp16-format=ieee -mword-relocations \
                 -DPRODUCT=WAVE -DPRODUCT_WAVE \
                 -I$(SDK_DIR)/include \
                 -I$(REPO_ROOT)/synth/include \
                 -I$(REPO_ROOT)/synth/config \
                 -I$(REPO_ROOT)/util/include \
                 -I$(REPO_ROOT)/util/3rdparty \
                 -I$(REPO_ROOT)/thirdparty/boost/include \
                 -I$(REPO_ROOT)/thirdparty/enum_util/include

LDFLAGS       := -nostartfiles --specs=nano.specs \
                 -T$(SDK_DIR)/tools/psyn.ld \
                 -Wl,--gc-sections -Wl,--emit-relocs \
                 -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=calloc \
                 -Wl,--wrap=_malloc_r -Wl,--wrap=_free_r -Wl,--wrap=_calloc_r

all: $(BUILD_DIR)/CHIP.psyn $(BUILD_DIR)/MRPH.psyn $(BUILD_DIR)/LILI.psyn $(BUILD_DIR)/GORILLA.psyn $(BUILD_DIR)/CHILL.psyn $(BUILD_DIR)/GIBB.psyn $(BUILD_DIR)/HOWL.psyn $(BUILD_DIR)/MAND.psyn $(BUILD_DIR)/MANX.psyn $(BUILD_DIR)/MANW.psyn $(BUILD_DIR)/MONK.psyn $(BUILD_DIR)/GELA.psyn $(BUILD_DIR)/MANF.psyn

$(BUILD_DIR)/CHIP.elf: $(SDK_DIR)/engines/chip.cpp $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $< $(LDFLAGS) -o $@

HAS_SAMPLE_SLOTS ?= 0
SUPPORTS_IDLE_SLEEP ?= 1
HAS_VOICE_TICK_IDLE ?= 1

$(BUILD_DIR)/CHIP.psyn: $(BUILD_DIR)/CHIP.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "CHIP" \
		--display-name "Chiptune" \
		--patch-folder "CHIP" \
		--type-id-wave 12 \
		--type-id-play-tracker 8 \
		--default-voices 4 \
		--max-voices 8 \
		--output-channels 1 \
		--renders-aux 0 \
		--has-sample-slots $(HAS_SAMPLE_SLOTS) \
		--supports-idle-sleep $(SUPPORTS_IDLE_SLEEP) \
		--has-voice-tick-idle $(HAS_VOICE_TICK_IDLE)

# ---- MORPHANGUTAN (GibGob OS) ----
# the xPack toolchain needs the exception index symbols defined
PSYN_EXTRA_LDFLAGS ?= -Wl,--defsym=__exidx_start=0 -Wl,--defsym=__exidx_end=0

$(BUILD_DIR)/MRPH.elf: $(SDK_DIR)/engines/morphangutan.cpp $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/MRPH.psyn: $(BUILD_DIR)/MRPH.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "MRPH" \
		--display-name "Morphangutan" \
		--patch-folder "MORPHANGUTAN" \
		--type-id-wave 60 \
		--type-id-play-tracker 60 \
		--default-voices 6 \
		--max-voices 8 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 1

# ---- LILITRON (GibGob OS): the voice is /SynthSamples/LILI/LILITRON.wav ----
$(BUILD_DIR)/LILI.elf: $(SDK_DIR)/engines/lilitron.cpp $(SDK_DIR)/engines/lilitron/lilitron_table.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/LILI.psyn: $(BUILD_DIR)/LILI.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "LILI" \
		--display-name "Lilitron" \
		--patch-folder "LILITRON" \
		--type-id-wave 61 \
		--type-id-play-tracker 61 \
		--default-voices 4 \
		--max-voices 4 \
		--output-channels 1 \
		--renders-aux 0 \
		--has-sample-slots 1 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

# ---- GORILLAGRAIN (GibGob OS): granular; samples in /SynthSamples/GORILLA/ ----
$(BUILD_DIR)/GORILLA.elf: $(SDK_DIR)/engines/gorillagrain.cpp $(SDK_DIR)/engines/gorillagrain/grain_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/GORILLA.psyn: $(BUILD_DIR)/GORILLA.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "GORILLA" \
		--display-name "GORILLAGRAIN" \
		--patch-folder "GORILLAGRAIN" \
		--type-id-wave 62 \
		--type-id-play-tracker 62 \
		--default-voices 4 \
		--max-voices 4 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 1 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 1

# a diagnosis build (beeps where the sound stops): build/diag/GORILLA.psyn
$(BUILD_DIR)/diag/GORILLA.elf: $(SDK_DIR)/engines/gorillagrain.cpp $(SDK_DIR)/engines/gorillagrain/grain_dsp.h
	@mkdir -p $(BUILD_DIR)/diag
	$(CXX) $(CXXFLAGS) -DGORILLA_DIAG -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/diag/GORILLA.psyn: $(BUILD_DIR)/diag/GORILLA.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py --elf $< --out $@ \
		--code-name "GORILLA" --display-name "GORILLAGRAIN" --patch-folder "GORILLAGRAIN" \
		--type-id-wave 62 --type-id-play-tracker 62 --default-voices 4 --max-voices 4 \
		--output-channels 2 --renders-aux 0 --has-sample-slots 1 --supports-idle-sleep 1 --has-voice-tick-idle 1

# the whole plugin (glue + DSP) through its C API, as the Tracker's loader drives it
GRAIN_HOST_INC := -I$(SDK_DIR)/include -I$(REPO_ROOT)/synth/include -I$(REPO_ROOT)/synth/config \
                  -I$(REPO_ROOT)/util/include -I$(REPO_ROOT)/util/3rdparty \
                  -I$(REPO_ROOT)/thirdparty/boost/include -I$(REPO_ROOT)/thirdparty/enum_util/include -I$(SDK_DIR)/engines
grain-plugin-test:
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/gorillagrain/plugin_harness.cpp -o $(BUILD_DIR)/grain_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/grain_plugin_harness $(SDK_DIR)/engines/gorillagrain/GORILLA.wav

grain-test:
	$(HOSTCXX) -O2 -std=c++20 -Wall -I$(SDK_DIR)/engines $(SDK_DIR)/engines/gorillagrain/grain_test.cpp -o $(BUILD_DIR)/grain_test
	$(BUILD_DIR)/grain_test

# ---- CHILLAMANG (GibGob OS): mellow tine electric piano, the cyber angelic look ----
$(BUILD_DIR)/CHILL.elf: $(SDK_DIR)/engines/chillamang.cpp $(SDK_DIR)/engines/chillamang/chill_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/CHILL.psyn: $(BUILD_DIR)/CHILL.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "CHILL" \
		--display-name "CHILLAMANG" \
		--patch-folder "CHILLAMANG" \
		--type-id-wave 63 \
		--type-id-play-tracker 63 \
		--default-voices 6 \
		--max-voices 8 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

chill-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -O2 -std=c++20 -Wall -I$(SDK_DIR)/engines $(SDK_DIR)/engines/chillamang/chill_test.cpp -o $(BUILD_DIR)/chill_test
	$(BUILD_DIR)/chill_test

chill-plugin-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/chillamang/plugin_harness.cpp -o $(BUILD_DIR)/chill_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/chill_plugin_harness

chill-previews:
	@mkdir -p $(BUILD_DIR)/chill_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall -I$(SDK_DIR)/engines $(SDK_DIR)/engines/chillamang/preview.cpp -o $(BUILD_DIR)/chill_preview
	$(BUILD_DIR)/chill_preview $(BUILD_DIR)/chill_previews

# ---- GIBBORGAN (GibGob OS): the organ for 90s house chords, the holy church rave look ----
$(BUILD_DIR)/GIBB.elf: $(SDK_DIR)/engines/gibborgan.cpp $(SDK_DIR)/engines/gibborgan/organ_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/GIBB.psyn: $(BUILD_DIR)/GIBB.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "GIBB" \
		--display-name "GIBBORGAN" \
		--patch-folder "GIBBORGAN" \
		--type-id-wave 64 \
		--type-id-play-tracker 64 \
		--default-voices 6 \
		--max-voices 8 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

organ-test:
	@mkdir -p $(BUILD_DIR)/organ_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall -I$(SDK_DIR)/engines $(SDK_DIR)/engines/gibborgan/organ_test.cpp -o $(BUILD_DIR)/organ_test
	$(BUILD_DIR)/organ_test $(BUILD_DIR)/organ_previews

organ-plugin-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/gibborgan/plugin_harness.cpp -o $(BUILD_DIR)/organ_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/organ_plugin_harness

# ---- HOWLER (GibGob OS): the acid bass (Open303 port), one voice, the acid house look ----
$(BUILD_DIR)/HOWL.elf: $(SDK_DIR)/engines/howler.cpp $(SDK_DIR)/engines/howler/howler_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/HOWL.psyn: $(BUILD_DIR)/HOWL.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "HOWL" \
		--display-name "HOWLER" \
		--patch-folder "HOWLER" \
		--type-id-wave 65 \
		--type-id-play-tracker 65 \
		--default-voices 1 \
		--max-voices 1 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

howl-test:
	@mkdir -p $(BUILD_DIR)/howl_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall -I$(SDK_DIR)/engines $(SDK_DIR)/engines/howler/howler_test.cpp -o $(BUILD_DIR)/howl_test
	$(BUILD_DIR)/howl_test $(BUILD_DIR)/howl_previews

howl-plugin-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/howler/plugin_harness.cpp -o $(BUILD_DIR)/howl_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/howl_plugin_harness

# ---- MANDRILL (GibGob OS): weird metal (FM strike, modal body, mangle, chaos), the liquid chrome look ----
$(BUILD_DIR)/MAND.elf: $(SDK_DIR)/engines/mandrill.cpp $(SDK_DIR)/engines/mandrill/mandrill_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/MAND.psyn: $(BUILD_DIR)/MAND.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "MAND" \
		--display-name "MANDRILL" \
		--patch-folder "MANDRILL" \
		--type-id-wave 66 \
		--type-id-play-tracker 66 \
		--default-voices 3 \
		--max-voices 4 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

mand-test:
	@mkdir -p $(BUILD_DIR)/mand_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall -I$(SDK_DIR)/engines $(SDK_DIR)/engines/mandrill/mandrill_test.cpp -o $(BUILD_DIR)/mand_test
	$(BUILD_DIR)/mand_test $(BUILD_DIR)/mand_previews

mand-plugin-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/mandrill/plugin_harness.cpp -o $(BUILD_DIR)/mand_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/mand_plugin_harness

# ---- MANDRILL X (GibGob OS): aggressive metal (sync source, dispersive waveguide, scream, destroy), the hazard look ----
$(BUILD_DIR)/MANX.elf: $(SDK_DIR)/engines/mandrillx.cpp $(SDK_DIR)/engines/mandrillx/mandrillx_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/MANX.psyn: $(BUILD_DIR)/MANX.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "MANX" \
		--display-name "MANDRILL X" \
		--patch-folder "MANDRILLX" \
		--type-id-wave 67 \
		--type-id-play-tracker 67 \
		--default-voices 3 \
		--max-voices 4 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

manx-test:
	@mkdir -p $(BUILD_DIR)/manx_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall -I$(SDK_DIR)/engines $(SDK_DIR)/engines/mandrillx/mandrillx_test.cpp -o $(BUILD_DIR)/manx_test
	$(BUILD_DIR)/manx_test $(BUILD_DIR)/manx_previews

manx-plugin-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/mandrillx/plugin_harness.cpp -o $(BUILD_DIR)/manx_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/manx_plugin_harness

# ---- MANDRILL W (GibGob OS): wild wavetables (generated mipmapped banks, warps, swarm, grit, destroy), the prism look ----
$(BUILD_DIR)/MANW.elf: $(SDK_DIR)/engines/mandrillw.cpp $(SDK_DIR)/engines/mandrillw/mandrillw_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/MANW.psyn: $(BUILD_DIR)/MANW.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "MANW" \
		--display-name "MANDRILL W" \
		--patch-folder "MANDRILLW" \
		--type-id-wave 68 \
		--type-id-play-tracker 68 \
		--default-voices 3 \
		--max-voices 6 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

manw-test:
	@mkdir -p $(BUILD_DIR)/manw_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall -I$(SDK_DIR)/engines $(SDK_DIR)/engines/mandrillw/mandrillw_test.cpp -o $(BUILD_DIR)/manw_test
	$(BUILD_DIR)/manw_test $(BUILD_DIR)/manw_previews

manw-plugin-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/mandrillw/plugin_harness.cpp -o $(BUILD_DIR)/manw_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/manw_plugin_harness

# ---- hardware test builds of MORPHANGUTAN (to find what the Tracker dislikes) ----
# TA: mono, no FX   TB: stereo, no FX   TC: sine test tone, mono, no FX   TD: full, automatic ID
MORPH_TEST_FLAGS_TA := -DMORPH_MONO -DMORPH_NO_FX
MORPH_TEST_FLAGS_TB := -DMORPH_NO_FX
MORPH_TEST_FLAGS_TC := -DMORPH_MONO -DMORPH_NO_FX -DMORPH_TEST_SINE
MORPH_TEST_FLAGS_TD :=
# TE: the real engine, stereo, no FX, beeps a code when it stays silent (see MORPH_DIAG)
MORPH_TEST_FLAGS_TE := -DMORPH_NO_FX -DMORPH_DIAG
MORPH_TEST_CH_TA := 1
# ---- MONKEE P (GibGob OS): warm dreamy modal electric piano, the dream look ----
$(BUILD_DIR)/MONK.elf: $(SDK_DIR)/engines/monkeep.cpp $(SDK_DIR)/engines/monkeep/monkeep_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/MONK.psyn: $(BUILD_DIR)/MONK.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "MONK" \
		--display-name "Monkee P" \
		--patch-folder "MONK" \
		--type-id-wave 69 \
		--type-id-play-tracker 69 \
		--default-voices 8 \
		--max-voices 8 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

monk-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -O2 -std=c++20 -Wall -I$(SDK_DIR)/engines $(SDK_DIR)/engines/monkeep/monkeep_test.cpp -o $(BUILD_DIR)/monk_test
	$(BUILD_DIR)/monk_test

monk-plugin-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/monkeep/plugin_harness.cpp -o $(BUILD_DIR)/monk_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/monk_plugin_harness

monk-previews:
	@mkdir -p $(BUILD_DIR)/monk_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall -include algorithm -I$(SDK_DIR)/engines $(SDK_DIR)/engines/monkeep/preview.cpp -o $(BUILD_DIR)/monk_preview
	$(BUILD_DIR)/monk_preview $(BUILD_DIR)/monk_previews

# ---- HARMONKEY (was GELADA; code GELA) (GibGob OS): chord synth, one note = one chord (wavetable oscillators), the highland look ----
$(BUILD_DIR)/GELA.elf: $(SDK_DIR)/engines/gelada.cpp $(SDK_DIR)/engines/gelada/gelada_dsp.h $(SDK_DIR)/engines/monkeep/monkeep_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/GELA.psyn: $(BUILD_DIR)/GELA.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "GELA" \
		--display-name "Harmonkey" \
		--patch-folder "GELA" \
		--type-id-wave 70 \
		--type-id-play-tracker 70 \
		--default-voices 4 \
		--max-voices 6 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

gela-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -O2 -std=c++20 -Wall -include algorithm -include string -I$(SDK_DIR)/engines $(SDK_DIR)/engines/gelada/gelada_test.cpp -o $(BUILD_DIR)/gela_test
	$(BUILD_DIR)/gela_test

gela-plugin-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/gelada/plugin_harness.cpp -o $(BUILD_DIR)/gela_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/gela_plugin_harness

gela-previews:
	@mkdir -p $(BUILD_DIR)/gela_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall -include algorithm -I$(SDK_DIR)/engines $(SDK_DIR)/engines/gelada/preview.cpp -o $(BUILD_DIR)/gela_preview
	$(BUILD_DIR)/gela_preview $(BUILD_DIR)/gela_previews

# ---- MANDRILL F (GibGob OS): four-operator FM, fold/drive/crush, the inferno look ----
$(BUILD_DIR)/MANF.elf: $(SDK_DIR)/engines/mandrillf.cpp $(SDK_DIR)/engines/mandrillf/mandrillf_dsp.h $(SDK_DIR)/engines/monkeep/monkeep_dsp.h $(SDK_DIR)/engines/morphangutan/morph_dsp.h $(SDK_DIR)/include/psyn/psyn_plugin.h $(SDK_DIR)/include/psyn/psyn_cpp_bridge.h $(SDK_DIR)/tools/psyn.ld
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/MANF.psyn: $(BUILD_DIR)/MANF.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py \
		--elf $< \
		--out $@ \
		--code-name "MANF" \
		--display-name "MANDRILL F" \
		--patch-folder "MANF" \
		--type-id-wave 71 \
		--type-id-play-tracker 71 \
		--default-voices 6 \
		--max-voices 8 \
		--output-channels 2 \
		--renders-aux 0 \
		--has-sample-slots 0 \
		--supports-idle-sleep 1 \
		--has-voice-tick-idle 0

manf-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -O2 -std=c++20 -Wall -include algorithm -include string -I$(SDK_DIR)/engines $(SDK_DIR)/engines/mandrillf/mandrillf_test.cpp -o $(BUILD_DIR)/manf_test
	$(BUILD_DIR)/manf_test

manf-plugin-test:
	@mkdir -p $(BUILD_DIR)
	$(HOSTCXX) -std=c++20 -includecstdint -O3 -ffast-math -fno-exceptions -DPRODUCT=WAVE -DPRODUCT_WAVE \
		-D__dso_handle=psyn_test_dso_handle -D__cxa_atexit=psyn_test_cxa_atexit $(GRAIN_HOST_INC) \
		$(SDK_DIR)/engines/mandrillf/plugin_harness.cpp -o $(BUILD_DIR)/manf_plugin_harness
	GARBAGE=1 $(BUILD_DIR)/manf_plugin_harness

manf-previews:
	@mkdir -p $(BUILD_DIR)/manf_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall -include algorithm -I$(SDK_DIR)/engines $(SDK_DIR)/engines/mandrillf/preview.cpp -o $(BUILD_DIR)/manf_preview
	$(BUILD_DIR)/manf_preview $(BUILD_DIR)/manf_previews

MORPH_TEST_CH_TB := 2
MORPH_TEST_CH_TC := 1
MORPH_TEST_CH_TD := 2
MORPH_TEST_CH_TE := 2

$(BUILD_DIR)/MR%.elf: $(SDK_DIR)/engines/morphangutan.cpp $(SDK_DIR)/engines/morphangutan/morph_dsp.h
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(MORPH_TEST_FLAGS_$*) -I$(SDK_DIR)/engines $< $(LDFLAGS) $(PSYN_EXTRA_LDFLAGS) -o $@

$(BUILD_DIR)/MR%.psyn: $(BUILD_DIR)/MR%.elf $(SDK_DIR)/tools/psyn_builder.py
	$(PYTHON) $(SDK_DIR)/tools/psyn_builder.py --elf $< --out $@ \
		--code-name "MR$*" --display-name "Morph test $*" --patch-folder "MR$*" \
		--type-id-wave 0 --type-id-play-tracker 0 --default-voices 4 --max-voices 8 \
		--output-channels $(MORPH_TEST_CH_$*) --renders-aux 0 --has-sample-slots 0 \
		--supports-idle-sleep 1 --has-voice-tick-idle 1

morph-hwtest: $(BUILD_DIR)/MRTA.psyn $(BUILD_DIR)/MRTB.psyn $(BUILD_DIR)/MRTC.psyn $(BUILD_DIR)/MRTD.psyn $(BUILD_DIR)/MRTE.psyn

# host tests + WAV previews (runs on the computer, not the Tracker)
HOSTCXX ?= g++
morph-test:
	$(HOSTCXX) -O2 -std=c++20 -Wall $(SDK_DIR)/engines/morphangutan/dsp_test.cpp -o $(BUILD_DIR)/morph_dsp_test
	$(BUILD_DIR)/morph_dsp_test

morph-previews:
	@mkdir -p $(BUILD_DIR)/morph_previews
	$(HOSTCXX) -O2 -std=c++20 -Wall $(SDK_DIR)/engines/morphangutan/preview.cpp -o $(BUILD_DIR)/morph_preview
	$(BUILD_DIR)/morph_preview $(BUILD_DIR)/morph_previews

# factory presets for every GibGob synth -> gibgob-synths/card/Patches/<code>/ (presets/<code>.txt)
presets:
	$(SDK_DIR)/tools/presets.sh

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all clean presets morph-test morph-previews morph-hwtest grain-test grain-plugin-test chill-test chill-plugin-test chill-previews organ-test organ-plugin-test howl-test howl-plugin-test mand-test mand-plugin-test manx-test manx-plugin-test manw-test manw-plugin-test monk-test monk-plugin-test monk-previews gela-test gela-plugin-test gela-previews manf-test manf-plugin-test manf-previews
