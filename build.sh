#!/bin/sh
# Builds Loudmix.exe with the portable Zig toolchain (clang + mingw-w64, static C++ runtime).
# UPDATE_REPO = the GitHub "owner/repo" whose Releases the built-in updater checks (empty = updates off).
#   e.g.  UPDATE_REPO=yourname/loudmix ./build.sh
set -e
cd "$(dirname "$0")"
UPDATE_REPO="${UPDATE_REPO:-}"
# BUNDLE_VBCABLE=1 puts the VB-CABLE driver pack inside the exe. VB-Audio's license does not allow that in a
# product you hand out without their agreement - public builds leave it at 0 and send users to vb-audio.com.
BUNDLE_VBCABLE="${BUNDLE_VBCABLE:-0}"
ZIG=third_party/zig/zig-x86_64-windows-0.17.1/zig.exe
IMGUI=third_party/imgui
RN=third_party/rnnoise
mkdir -p build/obj build/rn
if [ "$BUNDLE_VBCABLE" = "1" ]; then
  [ -f third_party/vbcable/VBCABLE_Driver_Pack46.zip ] || { echo "BUNDLE_VBCABLE=1 needs third_party/vbcable/VBCABLE_Driver_Pack46.zip"; exit 1; }
  echo '200 RCDATA "../third_party/vbcable/VBCABLE_Driver_Pack46.zip"' > build/bundle.rc
  echo "Bundling VB-CABLE (only with VB-Audio's agreement!)"
else
  echo '// VB-CABLE not bundled' > build/bundle.rc
fi
CXXFLAGS="-target x86_64-windows-gnu -std=c++17 -O2 -DNDEBUG -DIMGUI_DISABLE_DEMO_WINDOWS -DIMGUI_DISABLE_OBSOLETE_FUNCTIONS -DUNICODE -D_UNICODE -I$IMGUI -I$RN/include -Isrc -ffunction-sections -fdata-sections -fno-exceptions -Wno-unused-command-line-argument"
fail=0
# third-party objects only need building once
for f in imgui imgui_draw imgui_tables imgui_widgets backends/imgui_impl_win32 backends/imgui_impl_dx11; do
  o=build/obj/$(basename $f).o
  [ -f "$o" ] || $ZIG c++ $CXXFLAGS -c $IMGUI/$f.cpp -o $o &
done
RNF="-target x86_64-windows-gnu -O2 -DNDEBUG -DHAVE_CONFIG_H -Ires/rnnoise_cfg -I$RN/include -I$RN/src -ffunction-sections -fdata-sections -w"
for f in denoise rnn pitch kiss_fft celt_lpc nnet nnet_default parse_lpcnet_weights rnnoise_data rnnoise_tables x86/x86_dnn_map x86/x86cpu; do
  o=build/rn/$(basename $f).o
  [ -f "$o" ] || $ZIG cc $RNF -c $RN/src/$f.c -o $o &
done
[ -f build/rn/nnet_sse4_1.o ] || $ZIG cc $RNF -msse4.1 -c $RN/src/x86/nnet_sse4_1.c -o build/rn/nnet_sse4_1.o &
[ -f build/rn/nnet_avx2.o ] || $ZIG cc $RNF -mavx2 -mfma -c $RN/src/x86/nnet_avx2.c -o build/rn/nnet_avx2.o &
wait
OBJS=""
for f in src/*.cpp; do
  o=build/obj/$(basename $f .cpp).o
  ( $ZIG c++ $CXXFLAGS -DLOUDMIX_UPDATE_REPO="\"$UPDATE_REPO\"" -Wall -c $f -o $o || touch build/obj/FAILED ) &
  OBJS="$OBJS $o"
done
wait
if [ -f build/obj/FAILED ]; then rm -f build/obj/FAILED; echo "BUILD FAILED"; exit 1; fi
$ZIG c++ -target x86_64-windows-gnu $OBJS build/obj/imgui*.o build/rn/*.o res/app.rc -o build/Loudmix.exe \
  -Wl,--subsystem,windows -Wl,--gc-sections -s \
  -ld3d11 -ldxgi -ld3dcompiler_47 -ldwmapi -limm32 -lole32 -loleaut32 -luuid -lavrt \
  -lmfuuid -lshell32 -lcomdlg32 -lversion -lgdi32 -luser32 -lwintrust -lshcore -lwinhttp -lbcrypt
ls -la build/Loudmix.exe
