test -n "${BOOT_ORDER}" || setenv BOOT_ORDER "A B"
test -n "${BOOT_A_LEFT}" || setenv BOOT_A_LEFT 3
test -n "${BOOT_B_LEFT}" || setenv BOOT_B_LEFT 3

setenv bootpart
setenv raucslot
for BOOT_SLOT in "${BOOT_ORDER}"; do
  if test "x${bootpart}" != "x"; then
    true
  elif test "x${BOOT_SLOT}" = "xA"; then
    if test ${BOOT_A_LEFT} -gt 0; then
      setexpr BOOT_A_LEFT ${BOOT_A_LEFT} - 1
      echo "gatekeeper: booting slot A, ${BOOT_A_LEFT} attempts left"
      setenv bootpart 2
      setenv raucslot A
    fi
  elif test "x${BOOT_SLOT}" = "xB"; then
    if test ${BOOT_B_LEFT} -gt 0; then
      setexpr BOOT_B_LEFT ${BOOT_B_LEFT} - 1
      echo "gatekeeper: booting slot B, ${BOOT_B_LEFT} attempts left"
      setenv bootpart 3
      setenv raucslot B
    fi
  fi
done

if test -z "${bootpart}"; then
  echo "gatekeeper: no bootable slot left, resetting attempt counters"
  setenv BOOT_A_LEFT 3
  setenv BOOT_B_LEFT 3
  saveenv
  reset
fi
saveenv

setenv console ttyAMA0,115200
if test "${devtype}" = "virtio"; then
  fdt addr ${fdt_addr}
  fdt resize 8192
  load ${devtype} ${devnum}:${bootpart} ${ramdisk_addr_r} /boot/overlays/gatekeeper-sim.dtbo
  fdt apply ${ramdisk_addr_r}
fi

setenv bootargs "root=PARTUUID=6a7e0001-0${bootpart} rootwait ro rauc.slot=${raucslot} console=${console} panic=5 loglevel=4"
load ${devtype} ${devnum}:${bootpart} ${kernel_addr_r} /boot/Image
booti ${kernel_addr_r} - ${fdt_addr}
