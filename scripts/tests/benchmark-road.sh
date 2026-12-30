#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Benchmark's page about the road to the graphics chip: what it reads, on Macs that are made up; the page, on a screen of its own (Xvfb, 1024x768),
# with a stand-in that measures nothing; and what really measures, once. How fast anything is only a real Mac can say.
#   benchmark-road.sh                all of it
#   benchmark-road.sh shots          pictures of the page instead, to be looked at: BM_OUT/road-*.png   (BM_SCALE=1.5: larger text)
# BM_DIR, BM_DISPLAY: for a second run beside another. It's built with the address and undefined-behaviour checks.
set -u
SRC="$(cd "$(dirname "$0")/../.." && pwd)"; T=${BM_DIR:-/var/tmp/g4-benchmark-road}; B=$T/build; BR=$HOME/work/buildroot-ppc; H=$T/home; D=$B/benchmark; R=$T/roots; OUT="${BM_OUT:-$SRC/out/benchmark}"
. "$SRC/scripts/tests/own-procs.sh"
F=0; ok() { if eval "$2"; then echo "ok    $1"; else echo "FAIL  $1"; F=1; [ -z "${3:-}" ] || tail -n 6 "$3" | cut -c1-220; fi; }

# --- built, and the two copies
mkdir -p "$B" $H/.config/gtk-3.0 $T/runtime $T/share/themes $T/share/icons/hicolor/128x128/apps; chmod 700 $T/runtime; rm -rf "${R:?}"; mkdir "$R"
rsync -a --delete "$SRC/apps/benchmark" "$SRC/apps/wm" $B/
ok "shell/g4road.h is apps/benchmark/g4road.h" 'cmp -s "$SRC/shell/g4road.h" "$SRC/apps/benchmark/g4road.h"'
SAN="-O1 -g -fsanitize=address,undefined"
make -s -C $D clean; make -s -C $D g4-benchmark CFLAGS="$SAN" > $T/build.log 2>&1 && make -s -C $D g4-bench >> $T/build.log 2>&1 && gcc $SAN -Wall -Wextra -o $T/facts $D/tests/road.c >> $T/build.log 2>&1 && gcc -O1 -o $T/vmshot "$SRC/scripts/tests/vmshot.c" $(pkg-config --cflags --libs gtk+-3.0) >> $T/build.log 2>&1 &&
	make -s -C $B/wm clean && make -s -C $B/wm CFLAGS=-O1 > $T/wm-build.log 2>&1 || { tail -n 20 $T/build.log $T/wm-build.log; echo "it doesn't build"; exit 1; }
ok "it builds without a warning" '! grep -q "warning:" $T/build.log' $T/build.log
python3 $D/tests/road-roots.py "$R" || exit 2

# --- what's read. is ROOT KEY=VALUE...: those lines are in what it says
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1
is() {
	local r=$1 k miss=""; shift; $T/facts "$R/$r" > $T/$r.txt 2>&1 || miss="it ended with $?"
	for k in "$@"; do grep -qxF -- "$k" $T/$r.txt || miss="$miss $k (it's $(grep "^${k%%=*}=" $T/$r.txt));"; done
	[ -z "$miss" ] && echo "ok    $r: $*" || { echo "FAIL  $r: $miss"; F=1; }
}
if [ "${1:-}" != shots ]; then
	is agp4x there=1 chip=10de:0329 draws=nouveau "road=agp up" rate=4 up=1067 back=267 cpu=749 most=1000 bus=133.3 "memory=DDR SDRAM" speed=PC2700 core=150.0 core_most=150.0 vram=202.5
	is agp4x-no-log "road=agp up" rate=0 up=0 back=267
	is agp2x-told "road=agp up" rate=2 up=533
	is agp-refused "road=agp as pci" rate=0 up=267 back=267
	is agp-as-pci "road=agp as pci" pci=66.67 up=267 core=0.0 core_set=0.0
	is agp-old-kernel "road=agp as pci" up=267
	is radeon draws=radeon "road=agp as pci" up=267 cpu=749 most=1500 bus=166.7 core=0.0 core_set=391.8 vram_set=202.9
	is radeon-agp road=agp rate=4 up=1067 back=1067
	is radeon-by-hand draws=processor "road=agp as pci"
	is safe there=1 draws=processor "road=agp as pci" cpu=1000
	is safe-no-log draws=processor
	is pci33 road=pci pci=33.33 up=133 back=133 cpu=400 most=400 memory=SDRAM speed=PC100
	is pci66 road=pci pci=66.67 up=267
	is pci-no-66 road=pci pci=33.33 up=133
	is pci-not-said road=pci pci=0.00 up=0 back=0
	is rage draws=other "road=agp as pci" memory= speed=
	is no-chip there=0 road=unknown bus=0.0 up=0
	is nonsense there=1 bus=0.0 core=0.0 vram=0.0 core_set=0.0 vram_set=0.0 memory= speed=
	is empty there=0 draws=processor road=unknown cpu=0 most=0
fi

# --- the page
ln -sfn "$SRC/branding/desktop/theme" $T/share/themes/G4; cp "$SRC/apps/benchmark/g4-benchmark.png" $T/share/icons/hicolor/128x128/apps/
export DISPLAY=${BM_DISPLAY:-:258} HOME=$H XDG_CONFIG_HOME=$H/.config XDG_DATA_HOME=$H/.local/share XDG_CACHE_HOME=$T/cache XDG_RUNTIME_DIR=$T/runtime XDG_DATA_DIRS=$T/share:$BR/usr/share:/usr/local/share:/usr/share FONTCONFIG_FILE=$T/fonts.conf
export LANG=en_NZ.UTF-8 LC_ALL=en_NZ.UTF-8 NO_AT_BRIDGE=1 GTK_OVERLAY_SCROLLING=0 G4_BENCHMARK_NO_UNIQUE=1 GIO_USE_VFS=local G4_BENCHMARK_MODELS=$SRC/branding/system/models.txt FAKE_LOG=$T/fake.log
unset DBUS_SESSION_BUS_ADDRESS
cat > $T/fonts.conf <<CONF
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>$BR/usr/share/fonts/inter</dir><cachedir>$T/fccache</cachedir></fontconfig>
CONF
alive() { [ -s $T/$1.pid ] && kill -0 "$(cat $T/$1.pid)" 2>/dev/null; }
halt() { alive $1 && group_stop "$(cat $T/$1.pid)"; : > $T/$1.pid; }
ours() { alive xvfb && tr '\0' ' ' < /proc/$(cat $T/xvfb.pid)/cmdline | grep -q "^Xvfb $DISPLAY "; }
trap 'for p in other app wm xvfb; do halt $p; done' EXIT
look() {      # 0 | 1: Light, Dark
	printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter %s\ngtk-enable-animations = false\ngtk-shell-shows-menubar = true\ngtk-shell-shows-app-menu = true\n' "$(python3 -c "print(10 * ${BM_SCALE:-1})")" > $H/.config/gtk-3.0/settings.ini
	[ $1 = 1 ] && printf 'gtk-application-prefer-dark-theme = true\n' >> $H/.config/gtk-3.0/settings.ini
	halt wm; xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "$([ $1 = 1 ] && echo "dark accent=#0a84ff" || echo "light accent=#007aff")"
	setsid $B/wm/g4-wm > $T/wm.log 2>&1 < /dev/null & echo $! > $T/wm.pid; wm_up
}
app() {      # ROOT STEPS: started, and its steps gone through
	halt app; : > $T/app.log; : > $T/fake.log
	G4_ROAD_ROOT="$R/$1" G4_BENCHMARK_TEST="$2" setsid $D/g4-benchmark > $T/app.log 2>&1 < /dev/null & echo $! > $T/app.pid
	[ -n "${NOWAIT:-}" ] || until_said "test: done"
}
until_said() { local i; for i in $(seq ${WAIT:-240}); do grep -qsx "$1" $T/app.log && return 0; alive app || return 1; sleep .25; done; return 1; }
clean() { ! grep -q "WARNING\|CRITICAL\|runtime error\|AddressSanitizer" $T/app.log; }
has() { grep -qF -- "$1" $T/app.log; }
fake() { sed -n 1p $T/fake.log; }; said() { wc -l < $T/fake.log; }
gone() { local i; [ -n "$1" ] || return 1; for i in $(seq 40); do kill -0 "$1" 2>/dev/null || return 0; sleep .1; done; return 1; }
own_window() { xdotool search --onlyvisible --class g4-benchmark 2>/dev/null | tail -n 1; }
fits() { eval "$(xdotool getwindowgeometry --shell "$(own_window)" 2>/dev/null)"; [ "${WIDTH:-9999}" -le ${1:-800} ] && [ "${HEIGHT:-9999}" -le ${2:-640} ]; }
[ ! -e /tmp/.X11-unix/X${DISPLAY#:} ] || { echo "display $DISPLAY is someone else's"; exit 2; }
setsid Xvfb $DISPLAY -screen 0 1024x768x24 -noreset -nolisten tcp > $T/xvfb.log 2>&1 < /dev/null & echo $! > $T/xvfb.pid
x_up; ours || { echo "display $DISPLAY didn't start"; exit 2; }
xsetroot -solid '#6d8296' 2>/dev/null
OPEN="do=road,page=road"

if [ "${1:-}" = shots ]; then
	mkdir -p "$OUT"; export G4_BENCHMARK_ROAD=$D/tests/fake-road.py
	shot() { sleep .5; ours && $T/vmshot "$OUT/road-$1.png" > /dev/null && echo "$OUT/road-$1.png"; }
	for dark in 0 1; do
		look $dark; s=${BM_SCALE:+-$BM_SCALE}; [ $dark = 0 ] || s=$s-dark
		app agp4x ""; shot start$s
		app agp4x "$OPEN"; shot open$s
		FAKE_MS=150 app agp4x "$OPEN,do=road-start,road=12"; shot up$s; halt app
		FAKE_MS=5 app agp4x "$OPEN,do=road-start,road-ended"; shot end$s
		FAKE_MS=5 FAKE_ROAD=80.1,74.3,512.8 app radeon "$OPEN,do=road-start,road=50"; shot radeon$s
		app safe "$OPEN"; shot safe$s
		FAKE_MS=5 FAKE_ROAD=60.1,41.7,233.2 app pci33 "$OPEN,do=road-start,road-ended"; shot pci$s
	done
	exit 0
fi

look 0; export G4_BENCHMARK_ROAD=$D/tests/fake-road.py
app agp4x "$OPEN,words"
ok "AGP 4x: the page says so, and the clocks" 'clean && has "AGP 4x to the chip, 1,066 MB/s at most. Back as PCI at 66 MHz, 266 MB/s at most" && has "Processor, 749 MHz now, 1 GHz at most. Memory controller. Memory, DDR SDRAM, PC2700. Graphics chip, GeForce FX Go5200, 150 MHz now, 150 MHz at most. Its own memory, " && has "Bus: 133 MHz"' $T/app.log
ok "  opened, it measures nothing by itself" '[ ! -s $T/fake.log ] && ! has "words: Done"'
ok "  the window fits the screen" fits
printf 'gpu_core_mhz=100.0\ngpu_memory_mhz=202.5\ngpu_high_mhz=150\n' > $R/agp4x/run/g4linux/power; echo 1000000 > $R/agp4x/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq
app agp4x "$OPEN,words"; ok "other clocks: it says those" 'clean && has "Processor, 1 GHz now" && has "100 MHz now, 150 MHz at most"' $T/app.log

FAKE_MS=20 app agp4x "$OPEN,do=road-start,road-ended,words"
ok "measured: three figures, the middle ones, and it's done" 'clean && has "words: 196 MB/s" && has "words: 118 MB/s" && has "words: 737 MB/s" && has "words: Done" && gone $(fake)' $T/app.log
ok "  every line was answered, and only after it was drawn (55 ms and more)" '[ $(said) = 65 ] && [ "$(sed 1d $T/fake.log | sort -n | head -n 1)" -ge 55 ]' $T/fake.log
FAKE_MS=20 app agp4x "$OPEN,do=road-start,road=8,do=stop,words"; ok "stopped: it ends at once, and says so" 'clean && has "words: Stopped" && gone $(fake) && [ $(said) -lt 30 ]' $T/app.log
FAKE_MS=20 app agp4x "$OPEN,do=road-start,road=8,do=road-back,page=start"; ok "another page: it ends" 'clean && gone $(fake) && [ $(said) -lt 30 ]' $T/app.log
( export REAL_BENCH=$D/g4-bench G4_BENCHMARK_ENGINE=$D/tests/fake-bench.py FAKE_MS=60; app agp4x "$OPEN,do=road-start,road=8,do=quick,page=measure,do=stop,page=start" )
ok "a quick test while it measures: the road ends, and Stop is the test's" 'clean && has "test: done"' $T/app.log
FAKE_MS=20 NOWAIT=1 app agp4x "$OPEN,do=road-start,road=8,do=close"; for i in $(seq 40); do alive app || break; sleep .25; done; ok "the window closed: both have ended" '! alive app && gone $(fake) && clean' $T/app.log
FAKE_MS=50 NOWAIT=1 app agp4x "$OPEN,do=road-start"; for i in $(seq 80); do [ $(said) -ge 6 ] && break; sleep .1; done; mine=$(own_window)
G4_BENCHMARK_TEST="" setsid $D/g4-benchmark > $T/other.log 2>&1 < /dev/null & echo $! > $T/other.pid
for i in $(seq 80); do [ "$(own_window)" != "$mine" ] && [ "$(xdotool getactivewindow 2>/dev/null)" != "$mine" ] && break; sleep .25; done; sleep 1; n=$(said); sleep 2
ok "behind another window it waits: not a line in two seconds" '[ $n -ge 6 ] && [ $(said) = $n ] && kill -0 $(fake)' $T/fake.log
xdotool windowactivate "$mine"; for i in $(seq 80); do [ $(said) -gt $((n + 8)) ] && break; sleep .1; done; ok "  in front again: it goes on" '[ $(said) -gt $((n + 8)) ] && clean' $T/app.log
kill -9 "$(cat $T/app.pid)"; wait "$(cat $T/app.pid)" 2>/dev/null; ok "the window killed: what measures ends too" 'gone $(fake)'; halt other
FAKE_SORRY="the display can't share memory" app agp4x "$OPEN,do=road-start,road-ended,words"; ok "it can't be measured: it says so" 'clean && has "words: It couldn’t be measured on this screen."' $T/app.log

app radeon "$OPEN,words"; ok "a Radeon: AGP used as PCI, its clocks as the firmware set them" 'clean && has "AGP, used as PCI at 66 MHz. 266 MB/s at most, each way" && has "392 MHz, set by the firmware" && has "Its own memory, 203 MHz, set by the firmware" && has "Mobility Radeon 9600"' $T/app.log
app safe "$OPEN,words"; ok "Safe graphics: it says there's no road to measure, and has the clocks" 'clean && has "so there’s no road to measure" && has "Processor, 1 GHz now" && has "Graphics chip, GeForce4 MX" && has "clock not known"' $T/app.log
WAIT=16 app safe "$OPEN,do=road-start"; ok "  and can't be started" '[ ! -s $T/fake.log ] && ! has "test: done"' $T/app.log
app rage "$OPEN,words"; ok "a Rage 128: only Radeon and NVIDIA can be measured" 'clean && has "Only the roads to Radeon chips"' $T/app.log
app pci-not-said "$OPEN,words"; ok "PCI with a clock that nothing says: not known" 'clean && has "PCI. Its clock isn’t known"' $T/app.log
app no-chip "$OPEN,words"; ok "no graphics chip to be seen" 'clean && has "doesn’t say which graphics chip it has"' $T/app.log
app nonsense "$OPEN,words"; ok "nonsense for clocks: not known" 'clean && has "clock not known"' $T/app.log
app empty "$OPEN,words"; ok "nothing to be read at all" clean $T/app.log

# --- the same facts in System Information: its rows, from its own source with another main()
sed 's/int main(/int its_own_main(/' "$SRC/shell/g4-sysinfo.c" > $T/si.c; cat >> $T/si.c <<'C'
int main(int argc, char **argv)
{
	gtk_init(NULL, NULL);
	for (int i = 1; i < argc; i++) {
		struct g4_road r;
		GtkWidget *g = grid_new(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0)), *w, *v;
		g4_road_read(&r, argv[i]);
		road_rows(g, &r, !(r.core > 0));
		printf("%s", strrchr(argv[i], '/') + 1);
		for (int k = 0; (w = gtk_grid_get_child_at(GTK_GRID(g), 0, k)) && (v = gtk_grid_get_child_at(GTK_GRID(g), 1, k)); k++) printf("|%s=%s", gtk_label_get_text(GTK_LABEL(w)), gtk_label_get_text(GTK_LABEL(v)));
		printf("\n");
	}
	return 0;
}
C
make -s -n -C "$SRC/shell" -W g4-sysinfo.c g4-sysinfo | tail -n 1 | sed "s# -o g4-sysinfo g4-sysinfo.c# -Wno-unused-function -I'$SRC/shell' -o $T/si $T/si.c#; s# -O2# -O0#g" > $T/si.sh
if bash $T/si.sh > $T/si.log 2>&1; then
	(cd "$R" && $T/si "$R"/agp4x "$R"/agp4x-no-log "$R"/radeon "$R"/radeon-agp "$R"/pci33 "$R"/pci-not-said "$R"/safe) > $T/si.txt 2> $T/si.log
	rows() { ok "System Information, $1" "grep -qxF -- '$1$2' $T/si.txt" $T/si.txt; }
	rows agp4x "|Bus=AGP 4x to the chip, back as PCI at 66 MHz|Carries at Most=1,066 MB/s to the chip, 266 MB/s back"
	rows agp4x-no-log "|Bus=AGP to the chip, back as PCI at 66 MHz|Carries at Most=266 MB/s back"
	rows radeon "|Bus=AGP, used as PCI at 66 MHz|Carries at Most=266 MB/s each way|Core Clock=392 MHz, set by the firmware|Memory Clock=203 MHz, set by the firmware"
	rows radeon-agp "|Bus=AGP 4x, as its driver was told|Carries at Most=1,066 MB/s each way|Core Clock=392 MHz, set by the firmware|Memory Clock=203 MHz, set by the firmware"
	rows pci33 "|Bus=PCI at 33 MHz|Carries at Most=133 MB/s each way"
	rows pci-not-said "|Bus=PCI"
	rows safe "|Bus=AGP, used as PCI at 66 MHz|Carries at Most=266 MB/s each way"
else ok "System Information builds" false $T/si.log; fi

# --- what really measures: here a processor plays the chip, so the figures say nothing
unset G4_BENCHMARK_ROAD
s=$(date +%s); yes "" | $D/g4-benchmark --road > $T/run.txt 2> $T/run.err; e=$?; s=$(($(date +%s) - s))
ok "measured for real in $s s: 20 samples of each, their middle, and the right picture each time" '[ $e = 0 ] && [ ! -s $T/run.err ] && [ "$(grep -c "^up 0\|^up 1" $T/run.txt)" = 20 ] && [ "$(grep -c " done [1-9]" $T/run.txt)" = 3 ] && [ "$(wc -l < $T/run.txt)" = 65 ] && [ "$(tail -n 1 $T/run.txt)" = end ] && [ $s -le 45 ]' $T/run.txt
( sleep 1 ) | $D/g4-benchmark --road > $T/run.txt 2>&1; ok "nobody answers any more: it ends" '[ "$(wc -l < $T/run.txt)" -le 2 ]' $T/run.txt
DISPLAY=:9999 $D/g4-benchmark --road < /dev/null > $T/run.txt 2>&1; ok "no display: sorry" 'grep -q "^sorry there.s no display" $T/run.txt' $T/run.txt
WAIT=400 app agp4x "$OPEN,do=road-start,road-ended,words"; ok "the page with it: three figures" 'clean && has "words: Done" && [ "$(grep -c "^words: [1-9].* MB/s$" $T/app.log)" = 3 ]' $T/app.log
[ $F = 0 ] && echo "all ok"; exit $F
