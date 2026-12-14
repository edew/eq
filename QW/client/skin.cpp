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

#include "quake_definitions.h"
#include "loop_bound.h"

console_variable_t base_skin = {"baseskin", "base"};
console_variable_t no_skins = {"noskins", "0"};

static char all_skins[128];
constexpr int32_t CACHED_SKINS_MAX = 128;
static skin_t skins[CACHED_SKINS_MAX];
static int32_t skin_count;

// skin_find -> skin_skins_command -> skin_download_next -> skin_find is the only
// cycle here.  skin_skins_command empties the cache and NextDownload then adds at
// most one skin per player, so the inner skin_find can never find the cache
// full again: the cycle is at most one level deep.
static_assert(CLIENTS_MAX < CACHED_SKINS_MAX, "a flush must leave room for every player");
static bool skin_flushing;

/*
================
skin_find

  Determines the best skin for the given scoreboard
  slot, and sets scoreboard->skin

================
*/
// NOLINTNEXTLINE(misc-no-recursion): the skin cache flush is the only cycle and is one level deep: skin_flushing makes a second entry fatal
void skin_find(player_info_t *player_info) {
    assert_true(player_info != nullptr);
    assert_true(skin_count >= 0 && skin_count <= CACHED_SKINS_MAX);
    assert_true(base_skin.string != nullptr);
    skin_t *skin;
    int32_t i;
    const char *string;
    char name[128];

    if (all_skins[0]) {
        string_copy(name, all_skins);
    } else {
        string = info_value_get(player_info->user_info, "skin");
        if (string && string[0]) {
            string_copy(name, string);
        } else {
            string_copy(name, base_skin.string);
        }
    }

    if (strstr(name, "..") || *name == '.') {
        string_copy(name, "base");
    }

    path_extension_strip(name, name);

    for (i = 0; i < loop_bound_check(skin_count, CACHED_SKINS_MAX); i++) {
        if (!strcmp(name, skins[i].name)) {
            player_info->skin = &skins[i];
            // the pixels stay in the cache; the pointer is not needed.
            (void)skin_cache(player_info->skin);
            return;
        }
    }

    if (skin_count == CACHED_SKINS_MAX) { // ran out of spots, so flush everything
        if (skin_flushing) {
            system_error("Skin_Find: skin cache full during a flush");
        }
        skin_flushing = true;
        skin_skins_command();
        skin_flushing = false;
        return;
    }

    skin = &skins[skin_count];
    player_info->skin = skin;
    skin_count++;

    memory_set(skin, 0, sizeof(*skin));
    string_copy_count(skin->name, name, sizeof(skin->name) - 1);
}

// Release a skin whose PCX data ran out or overran its raster.
static void skin_malformed_discard(skin_t *skin, const char *name) {
    assert_true(skin != nullptr && name != nullptr);
    assert_true(skin->name[0] != '\0' || !skin->failed_load);
    cache_free(&skin->cache);
    skin->failed_load = true;
    console_printf("Skin %s was malformed.  You should delete it.\n", name);
}

// Run-length decode the PCX raster into the 320x200 skin cache block.
// Returns false (after discarding the skin) when the data is malformed.
[[nodiscard]] static bool
skin_pcx_decode(skin_t *skin, pcx_t *pcx, uint8_t *output, const char *name) {
    assert_true(skin != nullptr && pcx != nullptr);
    assert_true(output != nullptr && name != nullptr);
    uint8_t *raw_data = reinterpret_cast<uint8_t *>(pcx) + offsetof(pcx_t, data);
    uint8_t *pixel = output;
    memory_set(output, 0, 320 * 200);

    for (int32_t row = 0; row < loop_bound_check(pcx->y_max, 200); row++, pixel += 320) {
        int32_t x = 0;
        for (int32_t packet = 0; loop_iteration_check(x <= pcx->x_max, packet, FILE_LENGTH_MAX);
             packet++) {
            if (raw_data - reinterpret_cast<uint8_t *>(pcx) > file_size) {
                skin_malformed_discard(skin, name);
                return false;
            }
            int32_t data_byte = *raw_data++;
            int32_t run_length = 1;

            if ((data_byte & 0xC0) == 0xC0) {
                run_length = data_byte & 0x3F;
                if (raw_data - reinterpret_cast<uint8_t *>(pcx) > file_size) {
                    skin_malformed_discard(skin, name);
                    return false;
                }
                data_byte = *raw_data++;
            }

            // skin sanity check
            if (run_length + x > pcx->x_max + 2) {
                skin_malformed_discard(skin, name);
                return false;
            }
            for (int32_t run = 0; loop_iteration_check(run_length-- > 0, run, 64); run++) {
                assert_true(x >= 0 && pixel + x < output + 320 * 200);
                pixel[x++] = static_cast<uint8_t>(data_byte);
            }
        }
    }

    if (raw_data - reinterpret_cast<uint8_t *>(pcx) > file_size) {
        skin_malformed_discard(skin, name);
        return false;
    }
    return true;
}

// Load the skin's PCX file, falling back to the base skin. The name that was
// loaded is left in name (1024 bytes). Returns null and marks the skin failed
// when neither file exists.
[[nodiscard]] static uint8_t *skin_file_load(skin_t *skin, char (&name)[1024]) {
    assert_true(skin != nullptr);
    assert_true(strlen(skin->name) < sizeof(skin->name));
    string_format(name, "skins/%s.pcx", skin->name);
    uint8_t *raw_data = file_temporary_load(name);
    if (!raw_data) {
        console_printf("Couldn't load skin %s\n", name);
        string_format(name, "skins/%s.pcx", base_skin.string);
        raw_data = file_temporary_load(name);
        if (!raw_data) {
            skin->failed_load = true;
            return nullptr;
        }
    }
    return raw_data;
}

/*
==========
skin_cache

Returns a pointer to the skin bitmap, or NULL to use the default
==========
*/
uint8_t *skin_cache(skin_t *skin) {
    assert_true(skin != nullptr);
    assert_true(strlen(skin->name) < sizeof(skin->name));

    if (client_static.download_type == DOWNLOAD_TYPE_SKIN) {
        return NULL; // use base until downloaded
    }

    if (no_skins.integer == 1) { // JACK: So NOSKINS > 1 will show skins, but
        return NULL;             // not download new ones.
    }

    if (skin->failed_load) {
        return NULL;
    }

    uint8_t *output = static_cast<uint8_t *>(cache_check(&skin->cache));
    if (output) {
        return output;
    }

    //
    // load the pic from disk
    //
    char name[1024];
    uint8_t *raw_data = skin_file_load(skin, name);
    if (!raw_data) {
        return NULL;
    }

    //
    // parse the PCX file
    //
    pcx_t *pcx = reinterpret_cast<pcx_t *>(raw_data);

    if (pcx->manufacturer != 0x0a || pcx->version != 5 || pcx->encoding != 1 ||
        pcx->bits_per_pixel != 8 || pcx->x_max >= 320 || pcx->y_max >= 200) {
        skin->failed_load = true;
        console_printf("Bad skin %s\n", name);
        return NULL;
    }

    output = static_cast<uint8_t *>(cache_allocate(&skin->cache, 320 * 200, skin->name));
    if (!output) {
        system_error("Skin_Cache: couldn't allocate");
    }

    if (!skin_pcx_decode(skin, pcx, output, name)) {
        return NULL;
    }

    skin->failed_load = false;

    return output;
}

/*
=================
skin_download_next
=================
*/
// NOLINTNEXTLINE(misc-no-recursion): the skin cache flush is the only cycle and is one level deep: skin_flushing makes a second entry fatal
void skin_download_next(void) {
    assert_true(client_static.download_number >= 0 && client_static.download_number <= CLIENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    player_info_t *player_info;
    int32_t i;

    if (client_static.download_number == 0) {
        console_printf("Checking skins...\n");
    }
    client_static.download_type = DOWNLOAD_TYPE_SKIN;

    for (; client_static.download_number != CLIENTS_MAX; client_static.download_number++) {
        player_info = &client_state.players[client_static.download_number];
        if (!player_info->name[0]) {
            continue;
        }
        skin_find(player_info);
        if (static_cast<bool>(no_skins.value)) {
            continue;
        }
        if (!client_file_download_check(
                string_format_temporary("skins/%s.pcx", player_info->skin->name)
            )) {
            return; // started a download
        }
    }

    client_static.download_type = DOWNLOAD_TYPE_NONE;

    // now load them in for real
    for (i = 0; i < CLIENTS_MAX; i++) {
        player_info = &client_state.players[i];
        if (!player_info->name[0]) {
            continue;
        }
        // the pixels stay in the cache; the pointer is not needed.
        (void)skin_cache(player_info->skin);
        player_info->skin = NULL;
    }

    if (client_static.state != CLIENT_CONNECTION_STATE_ACTIVE) { // get next signon phase
        message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        message_string_write(
            &client_static.network_channel.message,
            string_format_temporary("begin %i", client_state.server_count)
        );
        cache_report(); // print remaining memory
    }
}

/*
==========
skin_skins_command

Refind all skins, downloading if needed.
==========
*/
// NOLINTNEXTLINE(misc-no-recursion): the skin cache flush is the only cycle and is one level deep: skin_flushing makes a second entry fatal
void skin_skins_command(void) {
    assert_true(skin_count >= 0 && skin_count <= CACHED_SKINS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    int32_t i;

    for (i = 0; i < loop_bound_check(skin_count, CACHED_SKINS_MAX); i++) {
        if (skins[i].cache.data) {
            cache_free(&skins[i].cache);
        }
    }
    skin_count = 0;

    client_static.download_number = 0;
    client_static.download_type = DOWNLOAD_TYPE_SKIN;
    skin_download_next();
}

/*
==========
skin_all_skins_command

Sets all skins to one specific one
==========
*/
void skin_all_skins_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(strlen(all_skins) < sizeof(all_skins));
    string_copy(all_skins, command_argument_get(1));
    skin_skins_command();
}
