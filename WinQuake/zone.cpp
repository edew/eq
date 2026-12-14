/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// zone.cpp

#include "quake_definitions.h"

constexpr int32_t DYNAMIC_SIZE = 0xc000;

constexpr int32_t ZONE_IDENTIFIER = 0x1d4a11;
constexpr int32_t FRAGMENT_MIN = 64;

typedef struct memory_block_t {
    int32_t size;       // including the header and possibly tiny fragments
    int32_t tag;        // a tag of 0 is a free block
    int32_t identifier; // should be ZONE_IDENTIFIER
    struct memory_block_t *next, *previous;
    int32_t pad; // pad to 64 bit boundary
} memory_block_t;

typedef struct {
    int32_t size;              // total bytes malloced, including header
    memory_block_t block_list; // start / end cap for linked list
    memory_block_t *rover;
} memory_zone_t;

// A block of the zone takes at least its header, and the zone lies inside the
// one block of memory that was allocated at startup.
constexpr uint32_t ZONE_BLOCKS_MAX = MEMORY_BLOCK_SIZE_MAX / sizeof(memory_block_t);

static void cache_low_free(int32_t new_low_hunk);
static void cache_high_free(int32_t new_high_hunk);

/*
==============================================================================

						ZONE MEMORY ALLOCATION

There is never any space between memblocks, and there will never be two
contiguous free memblocks.

The rover can be left pointing at a non-empty block

The zone calls are pretty much only used for small strings and structures,
all big things are allocated on the hunk.

The zone is a fixed pool: one hunk allocation of DYNAMIC_SIZE bytes (or -zone),
made when the memory block is set up. zone_allocate carves blocks out of it and
calls system_error when the pool has no room left; nothing grows it.
==============================================================================
*/

static memory_zone_t *main_zone;

static void zone_clear(memory_zone_t *zone, int32_t size);

/*
========================
zone_clear
========================
*/
void zone_clear(memory_zone_t *zone, int32_t size) {
    assert_true(zone != nullptr);
    assert_true(size >= 0);

    // set the entire zone to one free block

    memory_block_t *block;
    zone->block_list.next = zone->block_list.previous = block = reinterpret_cast<memory_block_t *>(
        reinterpret_cast<uint8_t *>(zone) + sizeof(memory_zone_t)
    );
    zone->block_list.tag = 1; // in use block
    zone->block_list.identifier = 0;
    zone->block_list.size = 0;
    zone->rover = block;

    block->previous = block->next = &zone->block_list;
    block->tag = 0; // free block
    block->identifier = ZONE_IDENTIFIER;
    block->size = static_cast<int32_t>(static_cast<uint32_t>(size) - sizeof(memory_zone_t));
}

/*
========================
zone_free
========================
*/
void zone_free(const void *pointer) {
    assert_true(main_zone != nullptr);

    if (!pointer) {
        system_error("Z_Free: NULL pointer");
    }

    memory_block_t *block = reinterpret_cast<memory_block_t *>(
        const_cast<uint8_t *>(static_cast<const uint8_t *>(pointer)) - sizeof(memory_block_t)
    );
    if (block->identifier != ZONE_IDENTIFIER) {
        system_error("Z_Free: freed a pointer without ZONEID");
    }
    if (block->tag == 0) {
        system_error("Z_Free: freed a freed pointer");
    }

    assert_true(block->size >= static_cast<int32_t>(sizeof(memory_block_t)));
    assert_true(block->size <= MEMORY_BLOCK_SIZE_MAX);

    block->tag = 0; // mark as free

    memory_block_t *other = block->previous;
    if (!other->tag) { // merge with previous free block
        other->size += block->size;
        other->next = block->next;
        other->next->previous = other;
        if (block == main_zone->rover) {
            main_zone->rover = other;
        }
        block = other;
    }

    other = block->next;
    if (!other->tag) { // merge the next free block onto the end
        block->size += other->size;
        block->next = other->next;
        block->next->previous = block;
        if (other == main_zone->rover) {
            main_zone->rover = block;
        }
    }
}

/*
========================
zone_allocate
========================
*/
[[nodiscard]] void *zone_allocate(int32_t size) {
    assert_true(size >= 0);

    assert_true(main_zone != nullptr);
    assert_true(size <= MEMORY_BLOCK_SIZE_MAX);

    zone_heap_check(); // DEBUG
    void *buffer = zone_tag_allocate(size, 1);
    if (!buffer) {
        system_error("Z_Malloc: failed on allocation of %i bytes", size);
    }
    memory_set(buffer, 0, size);

    // blocks are a multiple of eight bytes and the header is too
    assert_true((reinterpret_cast<uintptr_t>(buffer) & 7) == 0);
    return buffer;
}

// Scans the block list from the rover for the first free block of at least size bytes.
// Returns NULL when there is none.
[[nodiscard]] static memory_block_t *zone_free_block_find(int32_t size) {
    assert_true(main_zone != nullptr);
    assert_true(size > 0);

    memory_block_t *base = main_zone->rover;
    memory_block_t *rover = base;
    memory_block_t *start = base->previous;

    for (int32_t scanned = 0; loop_iteration_check(true, scanned, ZONE_BLOCKS_MAX + 1); scanned++) {
        if (rover == start) { // scaned all the way around the list
            return NULL;
        }
        if (rover->tag) {
            base = rover = rover->next;
        } else {
            rover = rover->next;
        }
        if (!base->tag && base->size >= size) {
            break;
        }
    }
    return base;
}

// Cuts the free fragment off the end of base, when what is left over after size bytes is
// big enough to be a block.
static void zone_block_split(memory_block_t *base, int32_t size) {
    assert_true(base != nullptr);
    assert_true(base->size >= size);

    int32_t extra = base->size - size;
    if (extra > FRAGMENT_MIN) { // there will be a free fragment after the allocated block
        memory_block_t *new_item =
            reinterpret_cast<memory_block_t *>(reinterpret_cast<uint8_t *>(base) + size);
        new_item->size = extra;
        new_item->tag = 0; // free block
        new_item->previous = base;
        new_item->identifier = ZONE_IDENTIFIER;
        new_item->next = base->next;
        new_item->next->previous = new_item;
        base->next = new_item;
        base->size = size;
    }
}

[[nodiscard]] void *zone_tag_allocate(int32_t size, int32_t tag) {
    assert_true(main_zone != nullptr);
    assert_true(size >= 0);

    if (!tag) {
        system_error("Z_TagMalloc: tried to use a 0 tag");
    }

    //
    // scan through the block list looking for the first free block
    // of sufficient size
    //
    size += sizeof(memory_block_t); // account for size of block header
    size += 4;                      // space for memory trash tester
    size = (size + 7) & ~7;         // align to 8-byte boundary

    memory_block_t *base = zone_free_block_find(size);
    if (base == NULL) {
        return NULL;
    }

    //
    // found a block big enough
    //
    zone_block_split(base, size);

    base->tag = tag; // no longer a free block

    main_zone->rover = base->next; // next allocation will start looking here

    base->identifier = ZONE_IDENTIFIER;

    // marker for memory trash testing
    *reinterpret_cast<int32_t *>(reinterpret_cast<uint8_t *>(base) + base->size - 4) =
        ZONE_IDENTIFIER;

    assert_true(base->size >= size);
    assert_true(base->tag == tag);
    return reinterpret_cast<uint8_t *>(base) + sizeof(memory_block_t);
}

/*
========================
zone_print
========================
*/
[[maybe_unused]] static void zone_print(memory_zone_t *zone) {
    assert_true(zone != nullptr);
    assert_true(main_zone != nullptr);
    assert_true(zone->block_list.next != nullptr);

    console_printf(
        "zone size: %i  location: %p\n", main_zone->size, static_cast<void *>(main_zone)
    );

    memory_block_t *block = zone->block_list.next;
    for (int32_t scanned = 0; loop_iteration_check(true, scanned, ZONE_BLOCKS_MAX);
         scanned++, block = block->next) {
        console_printf(
            "block:%p    size:%7i    tag:%3i\n", static_cast<void *>(block), block->size, block->tag
        );

        if (block->next == &zone->block_list) {
            break; // all blocks have been hit
        }
        if (reinterpret_cast<uint8_t *>(block) + block->size !=
            reinterpret_cast<uint8_t *>(block->next)) {
            console_printf("ERROR: block size does not touch the next block\n");
        }
        if (block->next->previous != block) {
            console_printf("ERROR: next block doesn't have proper back link\n");
        }
        if (!block->tag && !block->next->tag) {
            console_printf("ERROR: two consecutive free blocks\n");
        }
    }
}

/*
========================
zone_heap_check
========================
*/
void zone_heap_check(void) {
    assert_true(main_zone != nullptr);
    assert_true(main_zone->block_list.next != nullptr);

    memory_block_t *block = main_zone->block_list.next;
    for (int32_t scanned = 0; loop_iteration_check(true, scanned, ZONE_BLOCKS_MAX);
         scanned++, block = block->next) {
        if (block->next == &main_zone->block_list) {
            break; // all blocks have been hit
        }
        if (reinterpret_cast<uint8_t *>(block) + block->size !=
            reinterpret_cast<uint8_t *>(block->next)) {
            system_error("Z_CheckHeap: block size does not touch the next block\n");
        }
        if (block->next->previous != block) {
            system_error("Z_CheckHeap: next block doesn't have proper back link\n");
        }
        if (!block->tag && !block->next->tag) {
            system_error("Z_CheckHeap: two consecutive free blocks\n");
        }
    }
}

//============================================================================

constexpr int32_t HUNK_SENTINEL = 0x1df001ed;

typedef struct {
    int32_t sentinel;
    int32_t size; // including sizeof(hunk_t), -1 = not allocated
    char name[8];
} hunk_t;

// The hunk, the zone and the cache are fixed pools. memory_initialize receives
// the one block that main (system_linux.cpp) allocated at startup, and carves everything
// from it: the hunk takes its low end and its high end, the zone is a hunk
// allocation, and the cache fills what is left between the two ends. Nothing
// else in the engine allocates once the host is running. Every carve checks
// that it fits inside the block and calls system_error if it does not.

// A hunk allocation takes at least its sixteen byte header (checked in hunk_check).
constexpr uint32_t HUNK_BLOCKS_MAX = MEMORY_BLOCK_SIZE_MAX / 16;

static uint8_t *hunk_base;
static int32_t hunk_size;

static int32_t hunk_low_used;
static int32_t hunk_high_used;

static bool hunk_temporary_active;
static int32_t hunk_temporary_mark;

void render_textures_free(void);

/*
==============
hunk_check

Run consistancy and sentinal trahing checks
==============
*/
void hunk_check(void) {
    assert_true(hunk_base != nullptr);
    assert_true(hunk_low_used >= 0);
    assert_true(hunk_low_used <= hunk_size);

    hunk_t *hunk = reinterpret_cast<hunk_t *>(hunk_base);
    for (int32_t scanned = 0; loop_iteration_check(
             reinterpret_cast<uint8_t *>(hunk) != hunk_base + hunk_low_used,
             scanned,
             HUNK_BLOCKS_MAX
         );
         scanned++) {
        if (hunk->sentinel != HUNK_SENTINEL) {
            system_error("Hunk_Check: trahsed sentinal");
        }
        if (hunk->size < 16 ||
            hunk->size + reinterpret_cast<uint8_t *>(hunk) - hunk_base > hunk_size) {
            system_error("Hunk_Check: bad size");
        }
        hunk = reinterpret_cast<hunk_t *>(reinterpret_cast<uint8_t *>(hunk) + hunk->size);
    }
}

// Runs the consistancy checks on a hunk block.
static void hunk_block_check(const hunk_t *hunk) {
    assert_true(hunk != nullptr);
    assert_true(hunk_base != nullptr);

    if (hunk->sentinel != HUNK_SENTINEL) {
        system_error("Hunk_Check: trahsed sentinal");
    }
    if (hunk->size < 16 ||
        hunk->size + reinterpret_cast<const uint8_t *>(hunk) - hunk_base > hunk_size) {
        system_error("Hunk_Check: bad size");
    }
}

// Prints a hunk block, or the total of the blocks with its name when next starts another name.
static void hunk_block_print(
    const hunk_t *hunk,
    const hunk_t *next,
    const hunk_t *end_low,
    const hunk_t *end_high,
    bool print_all,
    int32_t &sum
) {
    assert_true(hunk != nullptr);
    assert_true(next != nullptr);

    char name[9];
    name[8] = 0;

    //
    // print the single block
    //
    // the result is the destination pointer
    (void)memcpy(name, hunk->name, 8);
    if (print_all) {
        console_printf("%8p :%8i %8s\n", static_cast<const void *>(hunk), hunk->size, name);
    }

    //
    // print the total
    //
    if (next == end_low || next == end_high || strncmp(hunk->name, next->name, 8) != 0) {
        if (!print_all) {
            console_printf("          :%8i %8s (TOTAL)\n", sum, name);
        }
        sum = 0;
    }
}

/*
==============
hunk_print

If "all" is specified, every single allocation is printed.
Otherwise, allocations with the same name will be totaled up before printing.
==============
*/
[[maybe_unused]] static void hunk_print(bool print_all) {
    assert_true(hunk_base != nullptr);
    assert_true(hunk_low_used + hunk_high_used <= hunk_size);

    int32_t sum = 0;
    int32_t total_blocks = 0;

    hunk_t *hunk = reinterpret_cast<hunk_t *>(hunk_base);
    hunk_t *end_low = reinterpret_cast<hunk_t *>(hunk_base + hunk_low_used);
    hunk_t *start_high = reinterpret_cast<hunk_t *>(hunk_base + hunk_size - hunk_high_used);
    hunk_t *end_high = reinterpret_cast<hunk_t *>(hunk_base + hunk_size);

    console_printf("          :%8i total hunk size\n", hunk_size);
    console_printf("-------------------------\n");

    for (int32_t scanned = 0; loop_iteration_check(true, scanned, HUNK_BLOCKS_MAX); scanned++) {
        //
        // skip to the high hunk if done with low hunk
        //
        if (hunk == end_low) {
            console_printf("-------------------------\n");
            console_printf(
                "          :%8i REMAINING\n", hunk_size - hunk_low_used - hunk_high_used
            );
            console_printf("-------------------------\n");
            hunk = start_high;
        }

        //
        // if totally done, break
        //
        if (hunk == end_high) {
            break;
        }

        hunk_block_check(hunk);

        hunk_t *next = reinterpret_cast<hunk_t *>(reinterpret_cast<uint8_t *>(hunk) + hunk->size);
        total_blocks++;
        sum += hunk->size;

        hunk_block_print(hunk, next, end_low, end_high, print_all, sum);

        hunk = next;
    }

    console_printf("-------------------------\n");
    console_printf("%8i total blocks\n", total_blocks);
}

/*
===================
hunk_name_allocate
===================
*/
[[nodiscard]] void *hunk_name_allocate(int32_t size, const char *name) {
    assert_true(name != nullptr);
    assert_true(hunk_base != nullptr);

    if (size < 0) {
        system_error("Hunk_Alloc: bad size: %i", size);
    }

    if (size > hunk_size) { // before the rounding below can overflow
        system_error("Hunk_Alloc: failed on %i bytes", size);
    }

    size = static_cast<int32_t>(sizeof(hunk_t) + (static_cast<uint32_t>((size + 15) & ~15)));

    if (hunk_size - hunk_low_used - hunk_high_used < size) {
        system_error("Hunk_Alloc: failed on %i bytes", size);
    }

    hunk_t *hunk = reinterpret_cast<hunk_t *>(hunk_base + hunk_low_used);
    hunk_low_used += size;

    cache_low_free(hunk_low_used);

    // the result is the destination pointer
    (void)memset(hunk, 0, static_cast<size_t>(size));

    hunk->size = size;
    hunk->sentinel = HUNK_SENTINEL;
    string_copy_limited(hunk->name, name, 8);

    assert_true(hunk_low_used + hunk_high_used <= hunk_size);
    return hunk + 1;
}

/*
===================
hunk_allocate
===================
*/
[[nodiscard]] void *hunk_allocate(int32_t size) {
    assert_true(size >= 0);
    assert_true(hunk_base != nullptr);

    void *buffer = hunk_name_allocate(size, "unknown");
    assert_true(buffer != nullptr);
    return buffer;
}

[[nodiscard]] int32_t hunk_low_mark(void) {
    assert_true(hunk_low_used >= 0);
    assert_true(hunk_low_used <= hunk_size);

    return hunk_low_used;
}

void hunk_low_mark_free_to(int32_t mark) {
    assert_true(hunk_base != nullptr);
    assert_true(hunk_low_used + hunk_high_used <= hunk_size);

    if (mark < 0 || mark > hunk_low_used) {
        system_error("Hunk_FreeToLowMark: bad mark %i", mark);
    }
    // the result is the destination pointer
    (void)memset(hunk_base + mark, 0, static_cast<size_t>(hunk_low_used - mark));
    hunk_low_used = mark;
}

[[nodiscard]] int32_t hunk_high_mark(void) {
    assert_true(hunk_base != nullptr);
    assert_true(hunk_high_used >= 0);

    if (hunk_temporary_active) {
        hunk_temporary_active = false;
        hunk_high_mark_free_to(hunk_temporary_mark);
    }

    return hunk_high_used;
}

static void hunk_high_free_to(int32_t mark) {
    assert_true(hunk_base != nullptr);
    assert_true(hunk_low_used + hunk_high_used <= hunk_size);

    if (mark < 0 || mark > hunk_high_used) {
        system_error("Hunk_FreeToHighMark: bad mark %i", mark);
    }
    // the result is the destination pointer
    (void)memset(
        hunk_base + hunk_size - hunk_high_used, 0, static_cast<size_t>(hunk_high_used - mark)
    );
    hunk_high_used = mark;
}

void hunk_high_mark_free_to(int32_t mark) {
    assert_true(hunk_base != nullptr);
    assert_true(hunk_high_used >= 0);

    if (hunk_temporary_active) {
        hunk_temporary_active = false;
        hunk_high_free_to(hunk_temporary_mark);
    }
    hunk_high_free_to(mark);
}

/*
===================
hunk_high_allocate_name
===================
*/
[[nodiscard]] void *hunk_high_allocate_name(int32_t size, const char *name) {
    assert_true(name != nullptr);
    assert_true(hunk_base != nullptr);

    if (size < 0) {
        system_error("Hunk_HighAllocName: bad size: %i", size);
    }

    if (hunk_temporary_active) {
        hunk_high_mark_free_to(hunk_temporary_mark);
        hunk_temporary_active = false;
    }

    if (size > hunk_size) { // before the rounding below can overflow
        console_printf("Hunk_HighAlloc: failed on %i bytes\n", size);
        return NULL;
    }

    size = static_cast<int32_t>(sizeof(hunk_t) + (static_cast<uint32_t>((size + 15) & ~15)));

    if (hunk_size - hunk_low_used - hunk_high_used < size) {
        console_printf("Hunk_HighAlloc: failed on %i bytes\n", size);
        return NULL;
    }

    hunk_high_used += size;
    cache_high_free(hunk_high_used);

    hunk_t *hunk = reinterpret_cast<hunk_t *>(hunk_base + hunk_size - hunk_high_used);

    // the result is the destination pointer
    (void)memset(hunk, 0, static_cast<size_t>(size));
    hunk->size = size;
    hunk->sentinel = HUNK_SENTINEL;
    string_copy_limited(hunk->name, name, 8);

    assert_true(hunk_low_used + hunk_high_used <= hunk_size);
    return hunk + 1;
}

/*
=================
hunk_temporary_allocate

Return space from the top of the hunk
=================
*/
[[nodiscard]] void *hunk_temporary_allocate(int32_t size) {
    assert_true(size >= 0);
    assert_true(size <= hunk_size);

    size = (size + 15) & ~15;

    if (hunk_temporary_active) {
        hunk_high_mark_free_to(hunk_temporary_mark);
        hunk_temporary_active = false;
    }

    hunk_temporary_mark = hunk_high_mark();

    void *buffer = hunk_high_allocate_name(size, "temp");

    hunk_temporary_active = true;

    assert_true(hunk_temporary_mark >= 0);
    assert_true(hunk_temporary_mark <= hunk_high_used);
    return buffer;
}

/*
===============================================================================

CACHE MEMORY

===============================================================================
*/

typedef struct cache_system_t {
    int32_t size; // including this header
    cache_user_t *user;
    char name[16];
    struct cache_system_t *previous, *next;
    struct cache_system_t *least_recently_used_previous,
        *least_recently_used_next; // for LRU flushing
} cache_system_t;

// A cache block takes at least its header, and lies inside the memory block.
constexpr uint32_t CACHE_BLOCKS_MAX = MEMORY_BLOCK_SIZE_MAX / sizeof(cache_system_t);

[[nodiscard]] static cache_system_t *cache_allocate_try(int32_t size, bool no_bottom);

static cache_system_t cache_head;

/*
===========
cache_move
===========
*/
static void cache_move(cache_system_t *cache_system) {
    assert_true(cache_system != nullptr);
    assert_true(cache_system->size >= static_cast<int32_t>(sizeof(cache_system_t)));
    assert_true(cache_system->user != nullptr);

    // we are clearing up space at the bottom, so only allocate it late
    cache_system_t *new_item = cache_allocate_try(cache_system->size, true);
    if (new_item) {
        //		console_printf ("cache_move ok\n");

        memory_copy(
            new_item + 1,
            cache_system + 1,
            static_cast<int32_t>(static_cast<uint32_t>(cache_system->size) - sizeof(cache_system_t))
        );
        new_item->user = cache_system->user;
        memory_copy(new_item->name, cache_system->name, sizeof(new_item->name));
        cache_free(cache_system->user);
        new_item->user->data = new_item + 1;
    } else {
        //		console_printf ("cache_move failed\n");

        cache_free(cache_system->user); // tough luck...
    }
}

/*
============
cache_low_free

Throw things out until the hunk can be expanded to the given point
============
*/
void cache_low_free(int32_t new_low_hunk) {
    assert_true(new_low_hunk >= 0);
    assert_true(new_low_hunk <= hunk_size);

    // every pass moves or frees the first block, which no block goes back before
    for (int32_t pass = 0; loop_iteration_check(true, pass, CACHE_BLOCKS_MAX); pass++) {
        cache_system_t *cache_system = cache_head.next;
        if (cache_system == &cache_head) {
            return; // nothing in cache at all
        }
        if (reinterpret_cast<uint8_t *>(cache_system) >= hunk_base + new_low_hunk) {
            return; // there is space to grow the hunk
        }
        cache_move(cache_system); // reclaim the space
    }
}

/*
============
cache_high_free

Throw things out until the hunk can be expanded to the given point
============
*/
void cache_high_free(int32_t new_high_hunk) {
    assert_true(new_high_hunk >= 0);
    assert_true(new_high_hunk <= hunk_size);

    cache_system_t *previous = NULL;
    // a block is moved once, and freed if it is still in the way the next time
    for (int32_t pass = 0; loop_iteration_check(true, pass, CACHE_BLOCKS_MAX * 2); pass++) {
        cache_system_t *cache_system = cache_head.previous;
        if (cache_system == &cache_head) {
            return; // nothing in cache at all
        }
        if (reinterpret_cast<uint8_t *>(cache_system) + cache_system->size <=
            hunk_base + hunk_size - new_high_hunk) {
            return; // there is space to grow the hunk
        }
        if (cache_system == previous) {
            cache_free(cache_system->user); // didn't move out of the way
        } else {
            cache_move(cache_system); // try to move it
            previous = cache_system;
        }
    }
}

static void cache_least_recently_used_unlink(cache_system_t *cache_system) {
    assert_true(cache_system != nullptr);
    assert_true(cache_system != &cache_head);

    if (!cache_system->least_recently_used_next || !cache_system->least_recently_used_previous) {
        system_error("Cache_UnlinkLRU: NULL link");
    }

    cache_system->least_recently_used_next->least_recently_used_previous =
        cache_system->least_recently_used_previous;
    cache_system->least_recently_used_previous->least_recently_used_next =
        cache_system->least_recently_used_next;

    cache_system->least_recently_used_previous = cache_system->least_recently_used_next = NULL;
}

static void cache_least_recently_used_make(cache_system_t *cache_system) {
    assert_true(cache_system != nullptr);
    assert_true(cache_head.least_recently_used_next != nullptr);

    if (cache_system->least_recently_used_next || cache_system->least_recently_used_previous) {
        system_error("Cache_MakeLRU: active link");
    }

    cache_head.least_recently_used_next->least_recently_used_previous = cache_system;
    cache_system->least_recently_used_next = cache_head.least_recently_used_next;
    cache_system->least_recently_used_previous = &cache_head;
    cache_head.least_recently_used_next = cache_system;
}

/*
============
cache_allocate_try

Looks for a free block of memory between the high and low hunk marks
Size should already include the header and padding
============
*/
// Initializes the block at new_item as a cache entry of size bytes, linked before the
// entry before in the cache list, and makes it the most recently used.
static void cache_block_insert(cache_system_t *new_item, int32_t size, cache_system_t *before) {
    assert_true(new_item != nullptr);
    assert_true(before != nullptr);

    // the result is the destination pointer
    (void)memset(new_item, 0, sizeof(*new_item));
    new_item->size = size;

    new_item->next = before;
    new_item->previous = before->previous;
    before->previous->next = new_item;
    before->previous = new_item;

    cache_least_recently_used_make(new_item);
}

[[nodiscard]] cache_system_t *cache_allocate_try(int32_t size, bool no_bottom) {
    assert_true(size >= 0);
    assert_true(hunk_base != nullptr);
    assert_true(cache_head.next != nullptr);

    // is the cache completely empty?

    if (!no_bottom && cache_head.previous == &cache_head) {
        if (hunk_size - hunk_high_used - hunk_low_used < size) {
            system_error("Cache_TryAlloc: %i is greater then free hunk", size);
        }

        cache_system_t *first_item = reinterpret_cast<cache_system_t *>(hunk_base + hunk_low_used);
        cache_block_insert(first_item, size, &cache_head);
        return first_item;
    }

    // search from the bottom up for space

    cache_system_t *new_item = reinterpret_cast<cache_system_t *>(hunk_base + hunk_low_used);
    cache_system_t *cache_system = cache_head.next;

    for (int32_t scanned = 0; loop_iteration_check(true, scanned, CACHE_BLOCKS_MAX + 1);
         scanned++) {
        if (!no_bottom || cache_system != cache_head.next) {
            if (reinterpret_cast<uint8_t *>(cache_system) - reinterpret_cast<uint8_t *>(new_item) >=
                size) { // found space
                cache_block_insert(new_item, size, cache_system);
                return new_item;
            }
        }

        // continue looking
        new_item = reinterpret_cast<cache_system_t *>(
            reinterpret_cast<uint8_t *>(cache_system) + cache_system->size
        );
        cache_system = cache_system->next;

        if (cache_system == &cache_head) {
            break;
        }
    }

    // try to allocate one at the very end
    if (hunk_base + hunk_size - hunk_high_used - reinterpret_cast<uint8_t *>(new_item) >= size) {
        cache_block_insert(new_item, size, &cache_head);
        return new_item;
    }

    return NULL; // couldn't allocate
}

/*
============
cache_flush

Throw everything out, so new data will be demand cached
============
*/
void cache_flush(void) {
    assert_true(cache_head.next != nullptr);
    assert_true(cache_head.previous != nullptr);

    for (int32_t freed = 0;
         loop_iteration_check(cache_head.next != &cache_head, freed, CACHE_BLOCKS_MAX);
         freed++) {
        cache_free(cache_head.next->user); // reclaim the space
    }
}

/*
============
cache_print

============
*/
[[maybe_unused]] static void cache_print(void) {
    assert_true(cache_head.next != nullptr);
    assert_true(hunk_low_used + hunk_high_used <= hunk_size);

    cache_system_t *cache_system = cache_head.next;
    for (int32_t walked = 0;
         loop_iteration_check(cache_system != &cache_head, walked, CACHE_BLOCKS_MAX);
         walked++, cache_system = cache_system->next) {
        console_printf("%8i : %s\n", cache_system->size, cache_system->name);
    }
}

/*
============
cache_report

============
*/
void cache_report(void) {
    assert_true(hunk_size >= 0);
    assert_true(hunk_low_used + hunk_high_used <= hunk_size);

    console_debug_printf(
        "%4.1f megabyte data cache\n",
        static_cast<double>(
            (static_cast<float>(hunk_size - hunk_high_used - hunk_low_used)) /
            static_cast<float>(1024 * 1024)
        )
    );
}

/*
============
cache_initialize

============
*/
static void cache_initialize(void) {
    // the cache starts in the hunk memory_initialize has just set up, empty
    assert_true(hunk_base != nullptr);
    assert_true(hunk_low_used == 0 && hunk_high_used == 0);

    cache_head.next = cache_head.previous = &cache_head;
    cache_head.least_recently_used_next = cache_head.least_recently_used_previous = &cache_head;

    command_add("flush", COMMAND_CACHE_FLUSH);
}

/*
==============
cache_free

Frees the memory and removes it from the LRU list
==============
*/
void cache_free(cache_user_t *cache_user) {
    assert_true(cache_user != nullptr);
    assert_true(hunk_base != nullptr);

    if (!cache_user->data) {
        system_error("Cache_Free: not allocated");
    }

    cache_system_t *cache_system = (static_cast<cache_system_t *>(cache_user->data)) - 1;
    assert_true(cache_system->user == cache_user);
    assert_true(cache_system->previous != nullptr && cache_system->next != nullptr);

    cache_system->previous->next = cache_system->next;
    cache_system->next->previous = cache_system->previous;
    cache_system->next = cache_system->previous = NULL;

    cache_user->data = NULL;

    cache_least_recently_used_unlink(cache_system);
}

/*
==============
cache_check
==============
*/
[[nodiscard]] void *cache_check(cache_user_t *cache_user) {
    assert_true(cache_user != nullptr);
    assert_true(hunk_base != nullptr);

    if (!cache_user->data) {
        return NULL;
    }

    cache_system_t *cache_system = (static_cast<cache_system_t *>(cache_user->data)) - 1;

    // move to head of LRU
    cache_least_recently_used_unlink(cache_system);
    cache_least_recently_used_make(cache_system);

    // cached data lies inside the memory block
    assert_true(static_cast<uint8_t *>(cache_user->data) > hunk_base);
    assert_true(static_cast<uint8_t *>(cache_user->data) < hunk_base + hunk_size);
    return cache_user->data;
}

/*
==============
cache_allocate
==============
*/
[[nodiscard]] void *cache_allocate(cache_user_t *cache_user, int32_t size, char *name) {
    assert_true(name != nullptr);
    assert_true(cache_user != nullptr);

    if (cache_user->data) {
        system_error("Cache_Alloc: allready allocated");
    }

    if (size <= 0) {
        system_error("Cache_Alloc: size %i", size);
    }

    size = static_cast<int32_t>(
        (static_cast<uint32_t>(size) + sizeof(cache_system_t) + 15) & static_cast<uint32_t>(~15)
    );

    // find memory for it; every pass but the last frees one block
    for (int32_t pass = 0; loop_iteration_check(true, pass, CACHE_BLOCKS_MAX + 1); pass++) {
        cache_system_t *cache_system = cache_allocate_try(size, false);
        if (cache_system) {
            // the result is the destination pointer
            (void)strncpy(cache_system->name, name, sizeof(cache_system->name) - 1);
            cache_user->data = cache_system + 1;
            cache_system->user = cache_user;
            break;
        }

        // free the least recently used cahedat
        if (cache_head.least_recently_used_previous == &cache_head) {
            system_error("Cache_Alloc: out of memory");
        }
        // not enough memory at all
        cache_free(cache_head.least_recently_used_previous->user);
    }

    assert_true(cache_user->data != nullptr);
    return cache_check(cache_user);
}

//============================================================================

/*
========================
memory_block_remaining
========================
*/
int32_t memory_block_remaining(const void *address) {
    assert_true(hunk_size >= 0);
    assert_true(hunk_base != nullptr || hunk_size == 0);
    const uint8_t *byte = static_cast<const uint8_t *>(address);
    if (hunk_base == nullptr || byte < hunk_base || byte >= hunk_base + hunk_size) {
        return 0;
    }
    return static_cast<int32_t>(hunk_base + hunk_size - byte);
}

//============================================================================

/*
========================
memory_initialize
========================
*/
void memory_initialize(void *buffer, int32_t size) {
    assert_true(size >= 0);
    assert_true(buffer != nullptr);
    assert_true(size <= MEMORY_BLOCK_SIZE_MAX);

    int32_t zone_size = DYNAMIC_SIZE;

    hunk_base = static_cast<uint8_t *>(buffer);
    hunk_size = size;
    hunk_low_used = 0;
    hunk_high_used = 0;

    cache_initialize();
    int32_t value = argument_find("-zone");
    if (value) {
        if (value < command_line_argument_count - 1) {
            assert_true((value + 1) >= 0);
            assert_true((value + 1) < array_count(command_line_argument_values));
            zone_size = string_to_integer(command_line_argument_values[value + 1]) * 1024;
        } else {
            system_error("Memory_Init: you must specify a size in KB after -zone");
        }
    }
    main_zone = static_cast<memory_zone_t *>(hunk_name_allocate(zone_size, "zone"));
    zone_clear(main_zone, zone_size);
}
