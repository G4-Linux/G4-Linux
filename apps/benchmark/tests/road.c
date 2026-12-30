/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What g4road.h reads under a made-up root, a line for each: scripts/tests/benchmark-road.sh makes the roots.   road ROOT */
#include "../g4road.h"

int main(int argc, char **argv)
{
	static const char *const kinds[] = { "unknown", "pci", "agp as pci", "agp up", "agp" }, *const who[] = { "processor", "nouveau", "radeon", "other" };
	struct g4_road r;
	g4_road_read(&r, argc > 1 ? argv[1] : "");
	printf("there=%d\nchip=%04x:%04x\ndriver=%s\ndraws=%s\nroad=%s\nrate=%d\npci=%.2f\nup=%.0f\nback=%.0f\n", r.there, r.vendor, r.device, r.driver, who[r.draws], kinds[r.kind], r.rate, r.pci_mhz, r.up_most, r.back_most);
	printf("cpu=%.0f\nmost=%.0f\nbus=%.1f\nmemory=%s\nspeed=%s\n", r.cpu, r.cpu_most, r.bus, r.memory, r.memory_speed);
	printf("core=%.1f\ncore_most=%.1f\nvram=%.1f\ncore_set=%.1f\nvram_set=%.1f\n", r.core, r.core_most, r.vram, r.core_set, r.vram_set);
	return 0;
}
