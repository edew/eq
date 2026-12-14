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

#include "quakeworld_shared_definitions.h"
#include "loop_bound.h"

// The memory manager is three allocators over ONE block, which the system
// layer allocates once at startup (memory_initialize receives it) and which
// is never grown or freed:
//  - the hunk takes memory from both ends of the block (low: loaded data,
//    high: temporary data) and is released only by returning to a mark;
//  - the zone is a small heap of its own, carved from the low hunk once, for
//    strings and small structures;
//  - the cache holds data that can be dropped and reloaded, carved from the
//    free space between the two hunk ends.
// Every carve checks the free space left and calls system_error on overrun.
// Walks over their lists are bounded by what the block can hold.
constexpr int32_t HUNK_SIZE_MAX = 1 << 30;
constexpr int32_t HUNK_ENTRIES_MAX = HUNK_SIZE_MAX / 16; // an entry is at least 16 bytes
constexpr int32_t CACHE_ENTRIES_MAX = HUNK_ENTRIES_MAX;

constexpr int32_t DYNAMIC_SIZE = 0x20000;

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

static void cache_low_free(int32_t low_hunk_new);
static void cache_high_free(int32_t high_hunk_new);

/*
==============================================================================

						ZONE MEMORY ALLOCATION

There is never any space between memblocks, and there will never be two
contiguous free memblocks.

The rover can be left pointing at a non-empty block

The zone calls are pretty much only used for small strings and structures,
all big things are allocated on the hunk.
==============================================================================
*/

static memory_zone_t *main_zone;

// a block is at least its header, so the block list is bounded by the block size
constexpr int32_t ZONE_BLOCKS_MAX = HUNK_SIZE_MAX / static_cast<int32_t>(sizeof(memory_block_t));

static void zone_clear(memory_zone_t *zone, int32_t size);

/*
========================
zone_clear
========================
*/
static void zone_clear(memory_zone_t *zone, int32_t size) {
    assert_true(zone != nullptr);
    assert_true(size > static_cast<int32_t>(sizeof(memory_zone_t) + sizeof(memory_block_t)));
    memory_block_t *block;

    // set the entire zone to one free block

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
    assert_true(block->size > static_cast<int32_t>(sizeof(memory_block_t)));
}

/*
========================
zone_free
========================
*/
void zone_free(const void *pointer) {
    assert_true(main_zone != nullptr); // memory_initialize ran

    if (!pointer) {
        system_error("Z_Free: NULL pointer");
    }

    memory_block_t *block;
    block = reinterpret_cast<memory_block_t *>(
        const_cast<uint8_t *>(static_cast<const uint8_t *>(pointer)) - sizeof(memory_block_t)
    );
    if (block->identifier != ZONE_IDENTIFIER) {
        system_error("Z_Free: freed a pointer without ZONEID");
    }
    if (block->tag == 0) {
        system_error("Z_Free: freed a freed pointer");
    }

    assert_true(block->size >= static_cast<int32_t>(sizeof(memory_block_t)));
    assert_true(block->previous != nullptr && block->next != nullptr);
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
void *zone_allocate(int32_t size) {
    assert_true(size >= 0);
    assert_true(main_zone != nullptr);
    void *buffer;

    zone_heap_check(); // DEBUG
    buffer = zone_tag_allocate(size, 1);
    if (!buffer) {
        system_error("Z_Malloc: failed on allocation of %i bytes", size);
    }
    memory_set(buffer, 0, size);

    assert_true(reinterpret_cast<uint8_t *>(buffer) >= reinterpret_cast<uint8_t *>(main_zone));
    return buffer;
}

// Takes size bytes off the front of a free block, leaving the rest as a new
// free fragment when it is large enough, and marks the block as in use.
static void zone_block_take(memory_block_t *base, int32_t size, int32_t tag) {
    assert_true(base != nullptr && main_zone != nullptr);
    assert_true(base->tag == 0 && base->size >= size);
    //
    // found a block big enough
    //
    const int32_t extra = base->size - size;
    if (extra > FRAGMENT_MIN) { // there will be a free fragment after the allocated block
        memory_block_t *item_new =
            reinterpret_cast<memory_block_t *>(reinterpret_cast<uint8_t *>(base) + size);
        item_new->size = extra;
        item_new->tag = 0; // free block
        item_new->previous = base;
        item_new->identifier = ZONE_IDENTIFIER;
        item_new->next = base->next;
        item_new->next->previous = item_new;
        base->next = item_new;
        base->size = size;
    }

    base->tag = tag; // no longer a free block

    main_zone->rover = base->next; // next allocation will start looking here

    base->identifier = ZONE_IDENTIFIER;

    // marker for memory trash testing
    *reinterpret_cast<int32_t *>(reinterpret_cast<uint8_t *>(base) + base->size - 4) =
        ZONE_IDENTIFIER;
}

void *zone_tag_allocate(int32_t size, int32_t tag) {
    assert_true(size >= 0);
    assert_true(main_zone != nullptr);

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

    memory_block_t *base = main_zone->rover;
    memory_block_t *rover = base;
    const memory_block_t *start = base->previous;

    for (int32_t iteration = 0; loop_iteration_check(
             iteration == 0 || (base->tag != 0 || base->size < size), iteration, ZONE_BLOCKS_MAX
         );
         iteration++) {
        if (rover == start) { // scaned all the way around the list
            return NULL;
        }
        if (rover->tag) {
            base = rover = rover->next;
        } else {
            rover = rover->next;
        }
    }

    zone_block_take(base, size, tag);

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

    console_printf(
        "zone size: %i  location: %p\n", main_zone->size, static_cast<const void *>(main_zone)
    );

    memory_block_t *block = zone->block_list.next;
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, ZONE_BLOCKS_MAX);
         iteration++, block = block->next) {
        console_printf(
            "block:%p    size:%7i    tag:%3i\n",
            static_cast<const void *>(block),
            block->size,
            block->tag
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
    assert_true(main_zone->rover != nullptr);

    memory_block_t *block = main_zone->block_list.next;
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, ZONE_BLOCKS_MAX);
         iteration++, block = block->next) {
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
    assert_true(hunk_low_used >= 0 && hunk_low_used <= hunk_size);

    hunk_t *hunk = reinterpret_cast<hunk_t *>(hunk_base);
    for (int32_t iteration = 0; loop_iteration_check(
             reinterpret_cast<uint8_t *>(hunk) != hunk_base + hunk_low_used,
             iteration,
             HUNK_ENTRIES_MAX
         );
         iteration++) {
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

// Checks the sentinel and size of a hunk entry; returns the entry after it.
[[nodiscard]] static hunk_t *hunk_entry_check(hunk_t *hunk) {
    assert_true(hunk != nullptr);
    assert_true(hunk_base != nullptr);
    if (hunk->sentinel != HUNK_SENTINEL) {
        system_error("Hunk_Check: trahsed sentinal");
    }
    if (hunk->size < 16 || hunk->size + reinterpret_cast<uint8_t *>(hunk) - hunk_base > hunk_size) {
        system_error("Hunk_Check: bad size");
    }
    return reinterpret_cast<hunk_t *>(reinterpret_cast<uint8_t *>(hunk) + hunk->size);
}

// Prints the free space between the low and the high hunk.
static void hunk_remaining_print(void) {
    assert_true(hunk_base != nullptr);
    assert_true(hunk_low_used + hunk_high_used <= hunk_size);
    console_printf("-------------------------\n");
    console_printf("          :%8i REMAINING\n", hunk_size - hunk_low_used - hunk_high_used);
    console_printf("-------------------------\n");
}

// Prints one hunk entry, or its name total when the next entry has another
// name.  Returns the running total for the next entry.
[[nodiscard]] static int32_t
hunk_entry_print(const hunk_t *hunk, const hunk_t *next, int32_t sum, bool print_all) {
    assert_true(hunk != nullptr && next != nullptr);
    assert_true(sum >= 0);
    const hunk_t *end_low = reinterpret_cast<hunk_t *>(hunk_base + hunk_low_used);
    const hunk_t *end_high = reinterpret_cast<hunk_t *>(hunk_base + hunk_size);
    char name[9];
    name[8] = 0;
    //
    // print the single block
    //
    memory_copy(name, hunk->name, 8);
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
    return sum;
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
    int32_t blocks_total = 0;

    hunk_t *hunk = reinterpret_cast<hunk_t *>(hunk_base);
    hunk_t *end_low = reinterpret_cast<hunk_t *>(hunk_base + hunk_low_used);
    hunk_t *start_high = reinterpret_cast<hunk_t *>(hunk_base + hunk_size - hunk_high_used);
    hunk_t *end_high = reinterpret_cast<hunk_t *>(hunk_base + hunk_size);

    console_printf("          :%8i total hunk size\n", hunk_size);
    console_printf("-------------------------\n");

    for (int32_t iteration = 0; loop_iteration_check(1, iteration, HUNK_ENTRIES_MAX); iteration++) {
        //
        // skip to the high hunk if done with low hunk
        //
        if (hunk == end_low) {
            hunk_remaining_print();
            hunk = start_high;
        }

        //
        // if totally done, break
        //
        if (hunk == end_high) {
            break;
        }

        //
        // run consistancy checks
        //
        hunk_t *next = hunk_entry_check(hunk);
        blocks_total++;
        sum += hunk->size;

        sum = hunk_entry_print(hunk, next, sum, print_all);

        hunk = next;
    }

    console_printf("-------------------------\n");
    console_printf("%8i total blocks\n", blocks_total);
}

/*
===================
hunk_name_allocate
===================
*/
void *hunk_name_allocate(int32_t size, const char *name) {
    assert_true(name != nullptr);
    assert_true(hunk_base != nullptr);
    assert_true(hunk_low_used >= 0 && hunk_high_used >= 0);

    if (size < 0) {
        system_error("Hunk_Alloc: bad size: %i", size);
    }

    size = static_cast<int32_t>(sizeof(hunk_t) + (static_cast<uint32_t>((size + 15) & ~15)));

    if (hunk_size - hunk_low_used - hunk_high_used < size) {
        //		system_error ("hunk_allocate: failed on %i bytes",size);
        system_error(
            "Not enough RAM allocated.  Try starting using \"-mem 16\" on the QuakeWorld command "
            "line."
        );
    }

    hunk_t *hunk = reinterpret_cast<hunk_t *>(hunk_base + hunk_low_used);
    hunk_low_used += size;

    cache_low_free(hunk_low_used);

    memory_set(hunk, 0, static_cast<size_t>(size));

    hunk->size = size;
    hunk->sentinel = HUNK_SENTINEL;
    string_copy_limit(hunk->name, name, 8);

    assert_true(hunk_low_used + hunk_high_used <= hunk_size);
    return hunk + 1;
}

/*
===================
hunk_allocate
===================
*/
void *hunk_allocate(int32_t size) {
    assert_true(size >= 0);
    assert_true(hunk_base != nullptr);
    return hunk_name_allocate(size, "unknown");
}

int32_t hunk_low_mark(void) {
    assert_true(hunk_low_used >= 0);
    assert_true(hunk_low_used <= hunk_size);
    return hunk_low_used;
}

void hunk_low_mark_free_to(int32_t mark) {
    assert_true(hunk_base != nullptr);
    assert_true(hunk_low_used <= hunk_size);
    if (mark < 0 || mark > hunk_low_used) {
        system_error("Hunk_FreeToLowMark: bad mark %i", mark);
    }
    memory_set(hunk_base + mark, 0, static_cast<size_t>(hunk_low_used - mark));
    hunk_low_used = mark;
}

int32_t hunk_high_mark(void) {
    assert_true(hunk_high_used >= 0);
    if (hunk_temporary_active) {
        hunk_temporary_active = false;
        hunk_high_mark_free_to(hunk_temporary_mark);
    }

    assert_true(hunk_high_used <= hunk_size);
    return hunk_high_used;
}

static void hunk_high_free_to(int32_t mark) {
    assert_true(hunk_base != nullptr);
    assert_true(hunk_high_used <= hunk_size);
    if (mark < 0 || mark > hunk_high_used) {
        system_error("Hunk_FreeToHighMark: bad mark %i", mark);
    }
    memory_set(
        hunk_base + hunk_size - hunk_high_used, 0, static_cast<size_t>(hunk_high_used - mark)
    );
    hunk_high_used = mark;
}

void hunk_high_mark_free_to(int32_t mark) {
    assert_true(mark >= 0);
    assert_true(!hunk_temporary_active || hunk_temporary_mark >= 0);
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
void *hunk_high_allocate_name(int32_t size, const char *name) {
    assert_true(name != nullptr);
    assert_true(hunk_base != nullptr);

    if (size < 0) {
        system_error("Hunk_HighAllocName: bad size: %i", size);
    }

    if (hunk_temporary_active) {
        hunk_high_mark_free_to(hunk_temporary_mark);
        hunk_temporary_active = false;
    }

    size = static_cast<int32_t>(sizeof(hunk_t) + (static_cast<uint32_t>((size + 15) & ~15)));

    if (hunk_size - hunk_low_used - hunk_high_used < size) {
        console_printf("Hunk_HighAlloc: failed on %i bytes\n", size);
        return NULL;
    }

    hunk_high_used += size;
    cache_high_free(hunk_high_used);

    hunk_t *hunk = reinterpret_cast<hunk_t *>(hunk_base + hunk_size - hunk_high_used);

    memory_set(hunk, 0, static_cast<size_t>(size));
    hunk->size = size;
    hunk->sentinel = HUNK_SENTINEL;
    string_copy_limit(hunk->name, name, 8);

    assert_true(hunk_low_used + hunk_high_used <= hunk_size);
    return hunk + 1;
}

/*
=================
hunk_temporary_allocate

Return space from the top of the hunk
=================
*/
void *hunk_temporary_allocate(int32_t size) {
    assert_true(size >= 0);
    assert_true(hunk_base != nullptr);
    void *buffer;

    size = (size + 15) & ~15;

    if (hunk_temporary_active) {
        hunk_high_mark_free_to(hunk_temporary_mark);
        hunk_temporary_active = false;
    }

    hunk_temporary_mark = hunk_high_mark();

    buffer = hunk_high_allocate_name(size, "temp");

    hunk_temporary_active = true;

    assert_true(hunk_temporary_mark >= 0 && hunk_temporary_mark <= hunk_high_used);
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

[[nodiscard]] static cache_system_t *cache_allocate_try(int32_t size, bool no_bottom);

static cache_system_t cache_head;

/*
===========
cache_move
===========
*/
static void cache_move(cache_system_t *cache_system) {
    assert_true(cache_system != nullptr);
    assert_true(cache_system->user != nullptr);
    assert_true(cache_system->size > static_cast<int32_t>(sizeof(cache_system_t)));

    // we are clearing up space at the bottom, so only allocate it late
    cache_system_t *item_new = cache_allocate_try(cache_system->size, true);
    if (item_new) {
        //		console_printf ("cache_move ok\n");

        memory_copy(
            item_new + 1,
            cache_system + 1,
            static_cast<int32_t>(static_cast<uint32_t>(cache_system->size) - sizeof(cache_system_t))
        );
        item_new->user = cache_system->user;
        memory_copy(item_new->name, cache_system->name, sizeof(item_new->name));
        cache_free(cache_system->user);
        item_new->user->data = item_new + 1;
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
static void cache_low_free(int32_t low_hunk_new) {
    assert_true(low_hunk_new >= 0);
    assert_true(low_hunk_new <= hunk_size);

    for (int32_t iteration = 0; loop_iteration_check(1, iteration, CACHE_ENTRIES_MAX);
         iteration++) {
        cache_system_t *cache_system = cache_head.next;
        if (cache_system == &cache_head) {
            return; // nothing in cache at all
        }
        if (reinterpret_cast<uint8_t *>(cache_system) >= hunk_base + low_hunk_new) {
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
static void cache_high_free(int32_t high_hunk_new) {
    assert_true(high_hunk_new >= 0);
    assert_true(high_hunk_new <= hunk_size);

    cache_system_t *previous = NULL;
    for (int32_t iteration = 0; loop_iteration_check(1, iteration, CACHE_ENTRIES_MAX);
         iteration++) {
        cache_system_t *cache_system = cache_head.previous;
        if (cache_system == &cache_head) {
            return; // nothing in cache at all
        }
        if (reinterpret_cast<uint8_t *>(cache_system) + cache_system->size <=
            hunk_base + hunk_size - high_hunk_new) {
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
    assert_true(cache_system != &cache_head); // the list head is never unlinked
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
    assert_true(cache_system != &cache_head);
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
// Makes a cache block of size bytes at item_new and links it before the
// block next, or at the very end of the list when next is the list head.
[[nodiscard]] static cache_system_t *
cache_block_link_before(cache_system_t *item_new, cache_system_t *next, int32_t size) {
    assert_true(item_new != nullptr && next != nullptr);
    assert_true(size > static_cast<int32_t>(sizeof(cache_system_t)));
    memory_set(item_new, 0, sizeof(*item_new));
    item_new->size = size;

    item_new->next = next;
    item_new->previous = next->previous;
    next->previous->next = item_new;
    next->previous = item_new;

    cache_least_recently_used_make(item_new);
    return item_new;
}

static cache_system_t *cache_allocate_try(int32_t size, bool no_bottom) {
    assert_true(size > static_cast<int32_t>(sizeof(cache_system_t)));
    assert_true((size & 15) == 0); // padded by cache_allocate

    // is the cache completely empty?

    if (!no_bottom && cache_head.previous == &cache_head) {
        if (hunk_size - hunk_high_used - hunk_low_used < size) {
            system_error("Cache_TryAlloc: %i is greater then free hunk", size);
        }

        cache_system_t *item_first = reinterpret_cast<cache_system_t *>(hunk_base + hunk_low_used);
        memory_set(item_first, 0, sizeof(*item_first));
        item_first->size = size;

        cache_head.previous = cache_head.next = item_first;
        item_first->previous = item_first->next = &cache_head;

        cache_least_recently_used_make(item_first);
        return item_first;
    }

    // search from the bottom up for space

    cache_system_t *item_new = reinterpret_cast<cache_system_t *>(hunk_base + hunk_low_used);
    cache_system_t *cache_system = cache_head.next;

    for (int32_t iteration = 0; loop_iteration_check(
             iteration == 0 || (cache_system != &cache_head), iteration, CACHE_ENTRIES_MAX
         );
         iteration++) {
        if (!no_bottom || cache_system != cache_head.next) {
            if (reinterpret_cast<uint8_t *>(cache_system) - reinterpret_cast<uint8_t *>(item_new) >=
                size) { // found space
                return cache_block_link_before(item_new, cache_system, size);
            }
        }

        // continue looking
        item_new = reinterpret_cast<cache_system_t *>(
            reinterpret_cast<uint8_t *>(cache_system) + cache_system->size
        );
        cache_system = cache_system->next;
    }

    // try to allocate one at the very end
    if (hunk_base + hunk_size - hunk_high_used - reinterpret_cast<uint8_t *>(item_new) >= size) {
        return cache_block_link_before(item_new, &cache_head, size);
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
    for (int32_t iteration = 0;
         loop_iteration_check(cache_head.next != &cache_head, iteration, CACHE_ENTRIES_MAX);
         iteration++) {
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
    assert_true(cache_head.previous != nullptr);

    cache_system_t *cache_system = cache_head.next;
    for (int32_t iteration = 0;
         loop_iteration_check(cache_system != &cache_head, iteration, CACHE_ENTRIES_MAX);
         iteration++, cache_system = cache_system->next) {
        console_printf("%8i : %s\n", cache_system->size, cache_system->name);
    }
}

/*
============
cache_report

============
*/
void cache_report(void) {
    assert_true(hunk_low_used + hunk_high_used <= hunk_size);
    assert_true(hunk_size > 0);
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
cache_compact

============
*/
[[maybe_unused]] static void cache_compact(void) {
}

/*
============
cache_initialize

============
*/
static void cache_initialize(void) {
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
void cache_free(cache_user_t *cache) {
    assert_true(cache != nullptr);
    assert_true(cache_head.next != nullptr);

    if (!cache->data) {
        system_error("Cache_Free: not allocated");
    }

    cache_system_t *cache_system = (static_cast<cache_system_t *>(cache->data)) - 1;

    assert_true(cache_system->previous != nullptr && cache_system->next != nullptr);
    assert_true(cache_system->user == cache);
    cache_system->previous->next = cache_system->next;
    cache_system->next->previous = cache_system->previous;
    cache_system->next = cache_system->previous = NULL;

    cache->data = NULL;

    cache_least_recently_used_unlink(cache_system);
}

/*
==============
cache_check
==============
*/
void *cache_check(cache_user_t *cache) {
    assert_true(cache != nullptr);
    assert_true(cache_head.next != nullptr);

    if (!cache->data) {
        return NULL;
    }

    cache_system_t *cache_system = (static_cast<cache_system_t *>(cache->data)) - 1;

    // move to head of LRU
    cache_least_recently_used_unlink(cache_system);
    cache_least_recently_used_make(cache_system);

    assert_true(cache_system->user == cache);
    return cache->data;
}

/*
==============
cache_allocate
==============
*/
void *cache_allocate(cache_user_t *cache, int32_t size, char *name) {
    assert_true(cache != nullptr);
    assert_true(name != nullptr);

    if (cache->data) {
        system_error("Cache_Alloc: allready allocated");
    }

    if (size <= 0) {
        system_error("Cache_Alloc: size %i", size);
    }

    size = static_cast<int32_t>(
        (static_cast<uint32_t>(size) + sizeof(cache_system_t) + 15) & static_cast<uint32_t>(~15)
    );

    // find memory for it
    for (int32_t iteration = 0; loop_iteration_check(1, iteration, CACHE_ENTRIES_MAX);
         iteration++) {
        cache_system_t *cache_system = cache_allocate_try(size, false);
        if (cache_system) {
            string_copy_count(cache_system->name, name, sizeof(cache_system->name) - 1);
            cache->data = cache_system + 1;
            cache_system->user = cache;
            break;
        }

        // free the least recently used cahedat
        if (cache_head.least_recently_used_previous == &cache_head) {
            system_error("Cache_Alloc: out of memory");
        }
        // not enough memory at all
        cache_free(cache_head.least_recently_used_previous->user);
    }

    assert_true(cache->data != nullptr);
    return cache_check(cache);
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
    assert_true(main_zone == nullptr); // the one block is set up once
    assert_true(command_line_argument_count >= 0);
    int32_t zone_size = DYNAMIC_SIZE;

    if (!buffer || size <= 0 || size > HUNK_SIZE_MAX) {
        system_error(
            "Memory_Init: the memory block must be 1 byte to %d bytes, not %d", HUNK_SIZE_MAX, size
        );
    }
    hunk_base = static_cast<uint8_t *>(buffer);
    hunk_size = size;
    hunk_low_used = 0;
    hunk_high_used = 0;

    cache_initialize();
    int32_t position = argument_find("-zone");
    if (position) {
        if (position < command_line_argument_count - 1) {
            zone_size = string_to_integer(command_line_argument_values[position + 1]) * 1024;
        } else {
            system_error("Memory_Init: you must specify a size in KB after -zone");
        }
    }
    main_zone = static_cast<memory_zone_t *>(hunk_name_allocate(zone_size, "zone"));
    zone_clear(main_zone, zone_size);
    assert_true(hunk_low_used >= zone_size); // the zone was carved from the low hunk
    assert_true(hunk_low_used <= hunk_size);
}
