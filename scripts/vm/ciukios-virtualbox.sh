#!/usr/bin/env bash
# VirtualBox 7.1, BIOS + PIIX IDE; creates only, never starts a guest.
set -euo pipefail
if [[ $# != 3 ]]; then
    echo "Usage: $0 ISO VM_NAME BASE_FOLDER" >&2
    exit 2
fi
iso=$(realpath -e -- "$1")
name=$2
base=$(realpath -m -- "$3")
vbox=${VBOXMANAGE:-VBoxManage}
if [[ ! -f "$iso" || -z "$name" || "$name" == .* || "$name" == *[!a-zA-Z0-9._\ -]* ]]; then
    echo 'Require an existing ISO and a VM name using letters, digits, spaces, dot, dash or underscore.' >&2
    exit 2
fi
directory="$base/$name"
if [[ -e "$directory" || -L "$directory" ]] || "$vbox" showvminfo "$name" >/dev/null 2>&1; then
    echo 'VM name or directory already exists; choose a fresh destination.' >&2
    exit 1
fi
mkdir -p -- "$base"
"$vbox" createvm --name "$name" --ostype Other --basefolder "$base" --register
"$vbox" modifyvm "$name" --chipset piix3 --firmware bios --cpus 1 --memory 512 \
    --acpi on --ioapic off --boot1 dvd --boot2 disk --boot3 none --boot4 none \
    --graphicscontroller vmsvga --vram 32 --accelerate-3d on \
    --keyboard ps2 --mouse ps2 \
    --nic1 nat --nic-type1 82540EM --cable-connected1 on \
    --audio-enabled on --audio-driver default --audio-controller ac97 --audio-codec stac9700 \
    --audio-out on --audio-in on \
    --uart1 0x3f8 4 --uart-type1 16550A --uart-mode1 file "$directory/serial.log"
"$vbox" storagectl "$name" --name IDE --add ide --controller PIIX4 --bootable on
"$vbox" createmedium disk --filename "$directory/ciukios.vdi" --size 4096 --format VDI --variant Standard
"$vbox" storageattach "$name" --storagectl IDE --port 0 --device 0 --type hdd \
    --medium "$directory/ciukios.vdi"
"$vbox" storageattach "$name" --storagectl IDE --port 1 --device 0 --type dvddrive --medium "$iso"
echo "VM created, not started. COM1: $directory/serial.log"
