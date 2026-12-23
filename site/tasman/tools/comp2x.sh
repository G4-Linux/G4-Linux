#!/bin/bash
# A copy of g4-compositor for the launch page's 2x screenshots only, in the forge VM: its
# shadow and corner sizes doubled for the 2x screen, and allowed to draw with Mesa's
# software OpenGL (the VM has no graphics chip; on a G4 it refuses software, rightly, as
# too slow to use). Built from a scratch copy of shell/; the tree is untouched.
set -eu
TOOLS2X=$(cd "$(dirname "$0")" && pwd)
. "$(dirname "$0")/repo.sh"      # (REPO)
SRC=${G4SITE_SRC:-$REPO}    # (or a private copy with patches not in this tree yet)
B=${G4SITE_BUILD:-${G4SITE_TMP:-$HOME/work/site27}/build}/comp2x
rm -rf "${B:?}" && mkdir -p "${B%/*}" && cp -a $SRC/shell $B && cd $B
sed -i 's/^#define SHADOW 12 /#define SHADOW 24 /; s/^#define SHADOW_DROP 3 /#define SHADOW_DROP 6 /; s/^#define MAX_CORNER 24 /#define MAX_CORNER 48 /' g4-compositor.c
sed -i 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) { XUngrabServer(dpy); die("no OpenGL hardware (software only)"); }/(void)renderer;   \/* (screenshots: software OpenGL allowed) *\//' g4-compositor.c
# (and in its proof, before that, that the graphics chip draws right)
sed -i 's/^\tif (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) { NO(.*); }$/\t(void)0;   \/* (screenshots: software OpenGL allowed here too) *\//' g4-compositor.c
[ $(grep -c 'screenshots: software OpenGL allowed' g4-compositor.c) = 2 ] || { echo "comp2x: the software check changed: update comp2x.sh"; exit 1; }
# A program says where its frosted glass is (_G4_GLASS_REGION) in its own, logical, pixels: twice that on the 2x
# screen. (Its frame's corners, _G4_FRAME, come from the 2x g4-wm already: not those.)
sed -i 's|^\t\t\tfor (unsigned long i = 0; ok \&\& i + 5 <= n \&\& w->nglass < 8; i += 5) {|\t\t\tfor (unsigned long k = 0; k < n; k++) v[k] *= 2;   /* (screenshots at 2x: logical pixels, doubled) */\n&|' g4-compositor.c
grep -q 'screenshots at 2x: logical pixels, doubled' g4-compositor.c || { echo "comp2x: the glass region's reading changed: update comp2x.sh"; exit 1; }
# (and where a window's icon is in the Dock, for the Genie: the Dock says it in logical pixels too)
sed -i 's/w->icon\[i\] = (int)g\[i\];/w->icon[i] = (int)g[i] * 2;/' g4-compositor.c
[ $(grep -c 'w->icon\[i\] = (int)g\[i\] \* 2;' g4-compositor.c) = 2 ] || { echo "comp2x: the Dock icon's place is read another way: update comp2x.sh"; exit 1; }
grep -c '^#define SHADOW 24\|^#define SHADOW_DROP 6\|^#define MAX_CORNER 48' g4-compositor.c
# (All Windows: names, the +, outlines and margins at 2x)
python3 -B "$TOOLS2X/sharp2x.py" compositor . > /dev/null || exit 1
[ -z "${G4SITE_DRY:-}" ] || exit 0      # (final.py --check: the changes fit, and that's all it asks)
nice make g4-compositor > build.log 2>&1 && ls -la g4-compositor | awk '{print $5, $9}'
