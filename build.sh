#!/bin/sh
# Ricompila il ponte come binario statico x86-64 (BTstack + libusb senza udev).
# Requisiti: build-essential pkg-config git curl bzip2 libusb-1.0-0-dev
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
W=${WORK:-/tmp/a894dsp-build}
mkdir -p "$W" && cd "$W"
[ -d btstack ] || git clone -q --depth 1 https://github.com/bluekitchen/btstack.git
[ -f libusb-1.0.27.tar.bz2 ] || curl -sLO https://github.com/libusb/libusb/releases/download/v1.0.27/libusb-1.0.27.tar.bz2
[ -d libusb-1.0.27 ] || tar xjf libusb-1.0.27.tar.bz2
if [ ! -f libusb-static/lib/libusb-1.0.a ]; then
  ( cd libusb-1.0.27 && ./configure -q --disable-udev --enable-static --disable-shared --prefix="$W/libusb-static" && make -s -j4 && make -s install ) >/dev/null
fi
cd btstack/port/libusb
make le_streamer_client -j4 >/dev/null          # genera gli oggetti di BTstack
OBJS="main.o btstack_stdin_posix.o btstack_tlv_posix.o hci_dump_posix_fs.o btstack_memory.o btstack_linked_list.o btstack_memory_pool.o btstack_run_loop.o btstack_util.o hci_transport_h2_libusb.o btstack_run_loop_posix.o le_device_db_tlv.o btstack_link_key_db_tlv.o wav_util.o btstack_network_posix.o btstack_audio_portaudio.o btstack_chipset_zephyr.o btstack_chipset_realtek.o rijndael.o btstack_signal.o ad_parser.o hci.o hci_cmd.o hci_dump.o hci_event.o hci_event_builder.o l2cap.o l2cap_signaling.o btstack_audio.o btstack_ltv_builder.o btstack_tlv.o btstack_tlv_builder.o btstack_crypto.o uECC.o sm.o att_dispatch.o gatt_client.o gatt_service_client.o battery_service_client.o device_information_service_client.o scan_parameters_service_client.o hids_host.o"
INC="-I. -I../../src/ble -I../../src/classic -I../../src/mesh -I../../src -I../../3rd-party/bluedroid/decoder/include -I../../3rd-party/bluedroid/encoder/include -I../../3rd-party/hxcmod-player -I../../3rd-party/lwip/core/src/include/ -I../../3rd-party/lwip/dhcp-server -I../../3rd-party/md5 -I../../3rd-party/micro-ecc -I../../3rd-party/yxml -I../../platform/lwip -I../../platform/lwip/port -I../../platform/posix -I../../platform/embedded -I../../3rd-party/tinydir -I../../3rd-party/rijndael -I../../chipset/realtek -I../../chipset/zephyr  -I$W/libusb-static/include/libusb-1.0"
cc -std=gnu99 -O2 -Wall $INC $OBJS "$HERE/src/a894dsp_bridge.c" -o "$HERE/prebuilt/a894dsp-bridge" \
   "$W/libusb-static/lib/libusb-1.0.a" -lm -lpthread -static
strip "$HERE/prebuilt/a894dsp-bridge"
echo "ok: $HERE/prebuilt/a894dsp-bridge"
