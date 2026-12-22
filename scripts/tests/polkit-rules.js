// SPDX-License-Identifier: GPL-2.0-or-later
// node scripts/tests/polkit-rules.js: what branding/system/polkit.rules lets an administrator's programs do with no password.
const fs = require("fs"), path = require("path"), vm = require("vm");
const mounts = {"/dev/hda3": "/\n", "/dev/hda2": "/boot/NWBB\n", "/dev/both": "/run/media/b/X\n/\n", "/dev/sda1": "/run/media/b/STICK\\x20ONE\n"};
const rules = [], R = {YES: "yes", AUTH_ADMIN: "ask", AUTH_ADMIN_KEEP: "ask", NO: "no", NOT_HANDLED: undefined};
vm.runInNewContext(fs.readFileSync(path.join(__dirname, "../../branding/system/polkit.rules"), "utf8"),
	{polkit: {addRule: f => rules.push(f), addAdminRule() {}, Result: R, spawn: a => { const m = mounts[a[a.length - 1]]; if (!m) throw "exit 1"; return m; }}});
const who = {user: "a", local: true, active: true, isInGroup: g => g == "wheel"};
const say = (id, w = who) => { for (const f of rules) { const r = f({id, lookup: k => k == "device" ? dev : undefined}, w); if (r) return r; } return "default"; };
let bad = 0, dev = "/dev/sda1";
const want = (r, ids, pre, w) => ids.split(" ").forEach(i => { const g = say(pre + i, w); if (g != r) { bad++; console.log(`FAIL ${i}: ${g}, not ${r}`); } });
const U = "org.freedesktop.udisks2.", L = "org.freedesktop.login1.";
want("yes", "filesystem-mount filesystem-mount-system filesystem-unmount-others encrypted-unlock eject-media power-off-drive loop-setup", U);
want("yes", "power-off reboot suspend hibernate power-off-ignore-inhibit reboot-multiple-sessions", L);
want("ask", "filesystem-take-ownership filesystem-take-ownership-system modify-device modify-device-system open-device open-device-system modify-system-configuration ata-secure-erase", U);
want("default", "something-new read-system-configuration-secrets filesystem-mount-x", U);
want("default", "manage attach-device set-user-linger something-new", L);
want("default", "filesystem-mount eject-media", U, {...who, isInGroup: () => false});
want("default", "filesystem-mount-system", U, {...who, active: false});
for (dev of ["/dev/hda3", "/dev/hda2", "/dev/both", "/dev/none", undefined]) { want("no", "filesystem-unmount-others", U); want("no", "filesystem-unmount-others", U, {...who, isInGroup: () => false}); }
console.log(bad ? `${bad} wrong` : "polkit rules: as they should be"); process.exit(bad ? 1 : 0);
