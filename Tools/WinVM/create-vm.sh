#!/usr/bin/env bash
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Creates the Windows 11 development VM (README.md, next to this file) and starts its unattended install:
#
#   Tools/WinVM/create-vm.sh --windows-iso <Win11.iso> --virtio-iso <virtio-win.iso> [options]
#
# Options (defaults in brackets):
#   --edition <name>        image in the ISO to install ["Windows 11 Pro"]
#   --product-key <key>     [Microsoft's generic Pro install key: installs, doesn't activate]
#   --memory <MiB>          [12288]
#   --vcpus <n>             [8]
#   --disk-size <GiB>       [160]
#   --time-zone <name>      Windows time zone name ["Eastern Standard Time"]
#
# Needs KVM (SVM on in the BIOS), libvirt (qemu:///system, user in the libvirt group), virt-install, swtpm, xorriso
# and edk2-ovmf. Keeps its state (password, SSH key, setup ISO) in ${XDG_DATA_HOME:-~/.local/share}/primal-winvm/;
# winvm.sh reads it from there. Takes 20-40 minutes; "winvm.sh wait" returns when SSH answers.
set -euo pipefail

readonly script_dir=$(cd "$(dirname "$0")" && pwd)
readonly state=${XDG_DATA_HOME:-$HOME/.local/share}/primal-winvm
readonly name=${WINVM_NAME:-primal-win11}
readonly connect=qemu:///system

windows_iso= virtio_iso=
edition='Windows 11 Pro'
product_key='VK7JG-NPHTM-C97JM-9MPGT-3V66T'
memory=12288 vcpus=8 disk_size=160
time_zone='Eastern Standard Time'

while (($#)); do
    case $1 in
        --windows-iso) windows_iso=$2; shift 2 ;;
        --virtio-iso) virtio_iso=$2; shift 2 ;;
        --edition) edition=$2; shift 2 ;;
        --product-key) product_key=$2; shift 2 ;;
        --memory) memory=$2; shift 2 ;;
        --vcpus) vcpus=$2; shift 2 ;;
        --disk-size) disk_size=$2; shift 2 ;;
        --time-zone) time_zone=$2; shift 2 ;;
        *) echo "Unknown option: $1 (see the top of $0)" >&2; exit 2 ;;
    esac
done

fail() {
    echo "create-vm.sh: $*" >&2
    exit 1
}

[[ -f $windows_iso ]] || fail "--windows-iso: no such file: '$windows_iso'"
[[ -f $virtio_iso ]] || fail "--virtio-iso: no such file: '$virtio_iso'"
[[ -e /dev/kvm ]] || fail "/dev/kvm is missing: turn on SVM (AMD-V) in the BIOS"
for tool in virsh virt-install xorriso swtpm ssh-keygen openssl; do
    command -v $tool > /dev/null || fail "$tool is missing (README.md, 'Host setup')"
done
virsh -c $connect list > /dev/null || fail "can't reach $connect: is libvirtd running and are you in the libvirt group?"
if virsh -c $connect dominfo "$name" &> /dev/null; then
    fail "a VM called $name exists already (remove it: README.md, 'Start over')"
fi

# Password and SSH key, made once and kept. The password is only for the console; the host logs on with the key.
mkdir -p "$state"
chmod 700 "$state"
if [[ ! -f $state/password ]]; then
    (umask 077 && openssl rand -base64 24 | tr -dc 'A-Za-z0-9' | head -c 20 > "$state/password")
fi
if [[ ! -f $state/winvm_key ]]; then
    ssh-keygen -q -t ed25519 -N '' -C primal-winvm -f "$state/winvm_key"
fi
readonly password=$(< "$state/password")
readonly user=primal

# The setup ISO: the answer file, the first-logon script and the public key.
setup_dir=$(mktemp -d)
trap 'rm -rf "$setup_dir"' EXIT
sed -e "s|@EDITION@|$edition|g" \
    -e "s|@PRODUCT_KEY@|$product_key|g" \
    -e "s|@COMPUTER_NAME@|PRIMAL-WINVM|g" \
    -e "s|@TIME_ZONE@|$time_zone|g" \
    -e "s|@USER@|$user|g" \
    -e "s|@PASSWORD@|$password|g" \
    "$script_dir/autounattend.xml" > "$setup_dir/autounattend.xml"
cp "$script_dir/firstlogon.ps1" "$setup_dir/"
cp "$state/winvm_key.pub" "$setup_dir/"
xorriso -as mkisofs -quiet -J -r -V WINVM_SETUP -o "$state/setup.iso" "$setup_dir"

# The ISOs go into libvirt's default storage pool, where the qemu process may read them (it can't read a home folder).
if ! virsh -c $connect pool-info default &> /dev/null; then
    virsh -c $connect pool-define-as default dir --target /var/lib/libvirt/images
    virsh -c $connect pool-build default
    virsh -c $connect pool-start default
    virsh -c $connect pool-autostart default
fi
upload() {
    local file=$1 volume=$2
    virsh -c $connect vol-delete --pool default "$volume" &> /dev/null || true
    virsh -c $connect vol-create-as default "$volume" "$(stat -c %s "$file")" --format raw > /dev/null
    echo "Uploading $(basename "$file") to the default pool as $volume"
    virsh -c $connect vol-upload --pool default "$volume" "$file"
}
upload "$windows_iso" winvm-windows.iso
upload "$virtio_iso" winvm-virtio.iso
upload "$state/setup.iso" winvm-setup.iso

# The VM. UEFI with Secure Boot (no keys enrolled; the answer file skips that check) and a TPM 2.0 for Windows 11.
# The empty disk boots first, so after the install Windows starts without the DVD prompt.
virt-install --connect $connect \
    --name "$name" --osinfo win11 \
    --memory "$memory" --vcpus "$vcpus" --cpu host-passthrough \
    --boot uefi,firmware.feature0.name=secure-boot,firmware.feature0.enabled=yes,firmware.feature1.name=enrolled-keys,firmware.feature1.enabled=no \
    --features smm.state=on \
    --tpm model=tpm-crb,backend.type=emulator,backend.version=2.0 \
    --disk pool=default,size="$disk_size",format=qcow2,bus=virtio,discard=unmap,boot.order=1 \
    --disk vol=default/winvm-windows.iso,device=cdrom,bus=sata,boot.order=2 \
    --disk vol=default/winvm-virtio.iso,device=cdrom,bus=sata \
    --disk vol=default/winvm-setup.iso,device=cdrom,bus=sata \
    --network network=default,model=virtio \
    --graphics spice --video virtio \
    --channel unix,target.type=virtio,target.name=org.qemu.guest_agent.0 \
    --import --noautoconsole

# Windows' DVD boot loader waits for a key ("Press any key to boot from CD or DVD"); without one it gives up.
echo 'Pressing Enter for the DVD boot prompt...'
for _ in $(seq 20); do
    sleep 1
    virsh -c $connect send-key "$name" KEY_ENTER &> /dev/null || true
done

cat << EOF

The install is running. Watch it with:   virt-viewer -c $connect $name
Wait for SSH (20-40 minutes):            Tools/WinVM/winvm.sh wait
Then:                                    Tools/WinVM/winvm.sh sync && Tools/WinVM/winvm.sh provision
EOF
