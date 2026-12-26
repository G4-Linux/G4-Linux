/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For Mesa's stand-in for a Radeon's kernel driver (src/amd/drm-shim): writes down every DRM_RADEON_CS, the commands a program hands to the chip.
 * RECORD: the file. For each: "G4CS", its number, how many chunks; each chunk's kind, length and words; then each buffer it names: handle, size, a sum for
 * each page of 4096 bytes (0: nothing but zeros), and the page itself if the buffer has no more than 65536 bytes. All in the Mac's own byte order. */
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

static FILE *rec_file;
static unsigned rec_n;
static void rec_put(uint32_t v) { fwrite(&v, 4, 1, rec_file); }

static uint32_t rec_sum(const uint32_t *d, unsigned words)
{
   uint32_t h = 2166136261u, any = 0;
   while (words--)
      any |= *d, h = (h ^ *d++) * 16777619u, h ^= h >> 15;
   return any ? h | 1 : 0;
}

static int rec_cs(int fd, unsigned long request, void *arg)
{
   struct drm_radeon_cs *cs = arg;
   const uint64_t *chunks = (const uint64_t *)(uintptr_t)cs->chunks;
   static uint32_t page[1024];
   unsigned keep = getenv("RECORD_KEEP") ? atoi(getenv("RECORD_KEEP")) : 65536;

   if (!rec_file) {
      const char *name = getenv("RECORD");
      if (!name || !(rec_file = fopen(name, "wbe")))
         return 0;
   }
   fwrite("G4CS", 4, 1, rec_file);
   rec_put(rec_n++);
   rec_put(cs->num_chunks);
   const struct drm_radeon_cs_reloc *relocs = NULL;
   unsigned nrelocs = 0;
   for (unsigned i = 0; i < cs->num_chunks; i++) {
      const struct drm_radeon_cs_chunk *c = (const void *)(uintptr_t)chunks[i];
      const void *data = (const void *)(uintptr_t)c->chunk_data;
      rec_put(c->chunk_id);
      rec_put(c->length_dw);
      fwrite(data, 4, c->length_dw, rec_file);
      if (c->chunk_id == RADEON_CHUNK_ID_RELOCS)
         relocs = data, nrelocs = c->length_dw * 4 / sizeof(*relocs);
   }
   struct shim_fd *shim_fd = drm_shim_fd_lookup(fd);
   for (unsigned i = 0; i < nrelocs; i++) {
      struct shim_bo *bo = drm_shim_bo_lookup(shim_fd, relocs[i].handle);
      unsigned size = bo ? bo->size : 0;
      rec_put(relocs[i].handle);
      rec_put(size);
      for (unsigned at = 0; at < size; at += 4096) {
         ssize_t got = pread64(shim_device.mem_fd, page, 4096, bo->mem_addr + at);
         rec_put(got == 4096 ? rec_sum(page, 1024) : 0xdeadbeef);
         if (size <= keep)
            fwrite(page, 4096, 1, rec_file);
      }
      if (bo)
         drm_shim_bo_put(bo);
   }
   fflush(rec_file);
   return 0;
}
