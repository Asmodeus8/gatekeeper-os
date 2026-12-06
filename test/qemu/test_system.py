import re

from wiegand import flip, h10301, h10302, h10306

ADA = (44, 31008)


def read_frame(vm, bits):
    vm.run("rm -f /tmp/frame; (head -n 1 /dev/wiegand0 > /tmp/frame & echo $! > /tmp/reader); sleep 0.5")
    vm.run(f"wiegand-sim send {bits}")
    vm.run("for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do [ -s /tmp/frame ] && break; sleep 0.1; done; kill $(cat /tmp/reader) 2>/dev/null; true")
    return vm.run("cat /tmp/frame")


def stats(vm):
    text = vm.run("cat /sys/class/misc/wiegand0/stats")
    return {k: int(v) for k, v in re.findall(r"(\w+) (\d+)", text)}


def last_event(vm):
    return vm.run("tail -n 1 /data/access/events.csv")


def swipe(vm, facility, number):
    vm.run(f"wiegand-sim send {h10301(facility, number)}; sleep 0.8")


def test_boots_slot_a_and_marks_it_good(vm):
    assert "rauc.slot=A" in vm.run("cat /proc/cmdline")
    vm.wait_for("systemctl show -p ActiveState --value gatekeeper-health", "active")
    assert vm.run("fw_printenv -n BOOT_A_LEFT") == "3"
    assert "booted" in vm.run("rauc status").lower()


def test_root_is_read_only_and_data_persists(vm):
    assert "Read-only" in vm.run("touch /etc/probe 2>&1", check=False)
    assert "/data" in vm.run("mount | grep ' /data '")


def test_driver_binds_from_the_device_tree(vm):
    assert vm.run("test -c /dev/wiegand0 && echo yes") == "yes"
    assert vm.run("cat /sys/class/misc/wiegand0/frame_timeout_ms") == "200"
    assert "wiegand_rx" in vm.run("lsmod")


def test_frames_of_each_format_reach_userspace(vm):
    vm.run("systemctl stop accessd")
    vm.run("wiegand-sim idle; sleep 0.5")
    before = stats(vm)
    assert read_frame(vm, h10301(*ADA)) == "26 44 31008"
    assert read_frame(vm, h10306(4321, 60000)) == "34 4321 60000"
    assert read_frame(vm, h10302(0x5A5A5A5A5)) == f"37 0 {0x5A5A5A5A5}"
    assert stats(vm)["ok"] == before["ok"] + 3


def test_bad_frames_are_counted_not_delivered(vm):
    before = stats(vm)
    assert read_frame(vm, flip(h10301(*ADA), 7)) == ""
    assert read_frame(vm, h10301(*ADA)[:-1]) == ""
    after = stats(vm)
    assert after["bad_parity"] == before["bad_parity"] + 1
    assert after["bad_length"] == before["bad_length"] + 1
    assert after["ok"] == before["ok"]


def test_allowed_card_unlocks_the_door_for_three_seconds(vm):
    vm.run("echo '44:31008 Ada Obi' > /data/access/cards.conf")
    vm.run("systemctl start accessd")
    vm.wait_for("systemctl is-active accessd", "active")
    vm.run("sleep 1")
    swipe(vm, *ADA)
    assert vm.run("wiegand-sim strike") == "1"
    assert last_event(vm).endswith(",granted,44,31008,Ada Obi")
    vm.run("sleep 3")
    assert vm.run("wiegand-sim strike") == "0"


def test_unknown_card_is_denied(vm):
    swipe(vm, 44, 31009)
    assert vm.run("wiegand-sim strike") == "0"
    assert ",denied,44,31009," in last_event(vm)


def test_card_added_at_runtime_after_reload(vm):
    vm.run("echo '12:7 Musa' >> /data/access/cards.conf && systemctl kill -s HUP accessd && sleep 0.5")
    swipe(vm, 12, 7)
    assert vm.run("wiegand-sim strike") == "1"
    vm.run("sleep 3.5")


def test_repeated_denials_lock_the_reader_out(vm):
    for n in range(4):
        swipe(vm, 99, n)
    swipe(vm, 99, 50)
    assert ",locked-out,99,50," in last_event(vm)
    swipe(vm, *ADA)
    assert vm.run("wiegand-sim strike") == "0"
    assert ",locked-out,44,31008," in last_event(vm)
    vm.run("sleep 12")
    swipe(vm, *ADA)
    assert vm.run("wiegand-sim strike") == "1"
    vm.run("sleep 3.5")


def test_forced_door_is_reported(vm):
    vm.run("wiegand-sim door open; sleep 0.5")
    assert ",door-forced," in last_event(vm)
    vm.run("wiegand-sim door closed; sleep 0.5")


def test_door_held_open_is_reported(vm):
    swipe(vm, *ADA)
    vm.run("wiegand-sim door open")
    vm.run("sleep 9")
    assert ",door-held," in last_event(vm)
    vm.run("wiegand-sim door closed; sleep 0.5")
    assert ",door-closed," in last_event(vm)


def test_daemon_is_restarted_if_it_dies(vm):
    old = vm.run("pidof accessd")
    vm.run("kill -9 $(pidof accessd)")
    vm.wait_for("systemctl is-active accessd", "active")
    vm.run("sleep 1")
    assert vm.run("pidof accessd") != old


def test_signed_update_switches_to_slot_b(vm, bundle_server):
    vm.run(f"wget -q -O /data/update.raucb {bundle_server}/gatekeeper-qemu.raucb", timeout=300)
    out = vm.run("rauc install /data/update.raucb 2>&1", timeout=600)
    assert "succeeded" in out
    assert vm.run("fw_printenv -n BOOT_ORDER") == "B A"
    vm.reboot()
    assert vm.boots[-1] == "B"
    assert "rauc.slot=B" in vm.run("cat /proc/cmdline")
    vm.wait_for("systemctl show -p ActiveState --value gatekeeper-health", "active")
    assert vm.run("fw_printenv -n BOOT_B_LEFT") == "3"
    assert vm.run("cat /data/access/cards.conf").startswith("44:31008")


def test_tampered_bundle_is_rejected(vm):
    vm.run("cp /data/update.raucb /tmp/bad.raucb && printf 'X' | dd of=/tmp/bad.raucb bs=1 seek=4096 conv=notrunc 2>/dev/null")
    out = vm.run("rauc install /tmp/bad.raucb 2>&1", timeout=300, check=False)
    assert "succeeded" not in out
    assert vm.run("fw_printenv -n BOOT_ORDER") == "B A"


def test_unhealthy_update_rolls_back(vm):
    out = vm.run("rauc install /data/update.raucb 2>&1", timeout=600)
    assert "succeeded" in out
    assert vm.run("fw_printenv -n BOOT_ORDER") == "A B"
    vm.run("mount /dev/disk/by-partuuid/6a7e0001-02 /mnt && touch /mnt/etc/gatekeeper/force-unhealthy && umount /mnt")
    start = len(vm.boots)
    vm.reboot(until="B")
    assert vm.boots[start:] == ["A", "A", "A", "B"]
    assert "rauc.slot=B" in vm.run("cat /proc/cmdline")
    assert vm.run("fw_printenv -n BOOT_A_LEFT") == "0"
    vm.wait_for("systemctl show -p ActiveState --value gatekeeper-health", "active")
    assert vm.run("systemctl is-active accessd") == "active"
