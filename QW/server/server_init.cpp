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

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

server_static_t server_static; // persistant server info
server_t server;               // local server

char local_models[MODELS_MAX][5]; // inline model names for precache

char local_info[LOCAL_INFO_STRING_MAX + 1]; // local game info

/*
================
server_model_index

================
*/
int32_t server_model_index(const char *name) {
    assert_true(server.state != SERVER_STATE_DEAD || name == nullptr || name[0] == 0);
    assert_true(
        server.model_precache[MODELS_MAX - 1] == nullptr || server.model_precache[0] != nullptr
    );

    if (!name || !name[0]) {
        return 0;
    }

    int32_t i;
    for (i = 0; i < MODELS_MAX && server.model_precache[i]; i++) {
        if (!strcmp(server.model_precache[i], name)) {
            return i;
        }
    }
    if (i == MODELS_MAX || !server.model_precache[i]) {
        server_error("SV_ModelIndex: model %s not precached", name);
    }
    assert_true(i > 0 && i < MODELS_MAX);
    return i;
}

/*
================
server_signon_flush

Moves to the next signon buffer if needed
================
*/
void server_signon_flush(void) {
    assert_true(
        server.signon_buffers_count >= 1 && server.signon_buffers_count < SIGNON_BUFFERS_MAX
    );
    assert_true(server.signon.size_current >= 0);
    if (server.signon.size_current < server.signon.size_max - 512) {
        return;
    }

    if (server.signon_buffers_count == SIGNON_BUFFERS_MAX - 1) {
        server_error("sv.num_signon_buffers == MAX_SIGNON_BUFFERS-1");
    }

    server.signon_buffer_size[server.signon_buffers_count - 1] = server.signon.size_current;
    server.signon.data = server.signon_buffers[server.signon_buffers_count];
    server.signon_buffers_count++;
    server.signon.size_current = 0;
}

/*
================
server_baseline_create

Entity baselines are used to compress the update messages
to the clients -- only the fields that differ from the
baseline will be transmitted
================
*/
static void server_baseline_create(void) {
    assert_true(server.edicts != nullptr);
    assert_true(server.edicts_count > CLIENTS_MAX && server.edicts_count <= EDICTS_MAX);

    edict_t *server_entity;
    int32_t entity_number;
    for (entity_number = 0; entity_number < loop_bound_check(server.edicts_count, EDICTS_MAX);
         entity_number++) {
        server_entity = edict_from_number(entity_number);
        if (server_entity->free) {
            continue;
        }
        // create baselines for all player slots,
        // and any other edict that has a visible model
        if (entity_number > CLIENTS_MAX && !static_cast<bool>(server_entity->v.modelindex)) {
            continue;
        }

        //
        // create entity baseline
        //
        vector_copy(server_entity->v.origin, server_entity->baseline.origin);
        vector_copy(server_entity->v.angles, server_entity->baseline.angles);
        server_entity->baseline.frame = static_cast<int32_t>(server_entity->v.frame);
        server_entity->baseline.skin_number = static_cast<int32_t>(server_entity->v.skin);
        if (entity_number > 0 && entity_number <= CLIENTS_MAX) {
            server_entity->baseline.color_map = entity_number;
            server_entity->baseline.model_index = server_model_index("progs/player.mdl");
        } else {
            server_entity->baseline.color_map = 0;
            server_entity->baseline.model_index =
                server_model_index(progs_string_get(server_entity->v.model));
        }

        //
        // flush the signon message out to a seperate buffer if
        // nearly full
        //
        server_signon_flush();

        //
        // add to the message
        //
        message_byte_write(&server.signon, SERVER_TO_CLIENT_SPAWN_BASELINE);
        message_short_write(&server.signon, entity_number);

        message_byte_write(&server.signon, server_entity->baseline.model_index);
        message_byte_write(&server.signon, server_entity->baseline.frame);
        message_byte_write(&server.signon, server_entity->baseline.color_map);
        message_byte_write(&server.signon, server_entity->baseline.skin_number);
        for (int32_t i = 0; i < 3; i++) {
            message_coordinate_write(&server.signon, server_entity->baseline.origin[i]);
            message_angle_write(&server.signon, server_entity->baseline.angles[i]);
        }
    }
}

/*
================
server_spawn_parameters_save

Grabs the current state of the progs serverinfo flags 
and each client for saving across the
transition to another level
================
*/
void server_spawn_parameters_save(void) {
    assert_true(server.state <= SERVER_STATE_ACTIVE);
    assert_true(server_static.spawn_count >= 0);

    if (!server.state) {
        return; // no progs loaded yet
    }

    // serverflags is the only game related thing maintained
    server_static.server_flags = static_cast<int32_t>(progs_global_struct->serverflags);

    int32_t i;
    for (i = 0, host_client = server_static.clients; i < CLIENTS_MAX; i++, host_client++) {
        if (host_client->state != CLIENT_SLOT_SPAWNED) {
            continue;
        }

        // needs to reconnect
        host_client->state = CLIENT_SLOT_CONNECTED;

        // call the progs to get default spawn parms for the new client
        progs_global_struct->self = edict_to_progs(host_client->edict);
        progs_program_execute(progs_global_struct->SetChangeParms);
        memory_copy(
            host_client->spawn_parameters,
            &progs_global_struct->parm1,
            sizeof(host_client->spawn_parameters)
        );
    }
}

/*
================
server_phs_calculate

Expands the PVS and calculates the PHS
(Potentially Hearable Set)
================
*/
[[nodiscard]] static int32_t server_pvs_build(int32_t number, int32_t row_bytes) {
    assert_true(number > 0 && number <= MAP_LEAFS_MAX);
    assert_true(row_bytes > 0 && row_bytes <= PVS_ROW_BYTES_MAX);
    server.pvs = static_cast<uint8_t *>(hunk_allocate(row_bytes * number));
    uint8_t *scan = server.pvs;
    int32_t vertex_count = 0;
    for (int32_t i = 0; i < loop_bound_check(number, MAP_LEAFS_MAX); i++, scan += row_bytes) {
        memory_copy(
            scan,
            model_leaf_pvs(server.world_model->leafs + i, server.world_model),
            static_cast<size_t>(row_bytes)
        );
        if (i == 0) {
            continue;
        }
        for (int32_t j = 0; j < loop_bound_check(number, MAP_LEAFS_MAX); j++) {
            if (scan[j >> 3] & (1 << (j & 7))) {
                vertex_count++;
            }
        }
    }
    return vertex_count;
}

static void server_phs_row_expand(
    uint32_t *destination, const uint8_t *scan, int32_t number, int32_t row_words
) {
    assert_true(destination != nullptr && scan != nullptr);
    assert_true(number > 0 && number <= MAP_LEAFS_MAX);
    assert_true(row_words > 0 && row_words <= PVS_ROW_WORDS_MAX);
    int32_t row_bytes = row_words * 4;
    for (int32_t j = 0; j < loop_bound_check(row_bytes, PVS_ROW_BYTES_MAX); j++) {
        int32_t bit_byte = scan[j];
        if (!bit_byte) {
            continue;
        }
        for (int32_t k = 0; k < 8; k++) {
            if (!(bit_byte & (1 << k))) {
                continue;
            }
            // or this pvs row into the phs
            // +1 because pvs is 1 based
            int32_t index = ((j << 3) + k + 1);
            if (index >= number) {
                continue;
            }
            uint32_t *source = reinterpret_cast<uint32_t *>(server.pvs) + index * row_words;
            for (int32_t length = 0; length < loop_bound_check(row_words, PVS_ROW_WORDS_MAX);
                 length++) {
                destination[length] |= source[length];
            }
        }
    }
}

[[nodiscard]] static int32_t server_phs_build(int32_t number, int32_t row_words) {
    assert_true(number > 0 && number <= MAP_LEAFS_MAX);
    assert_true(row_words > 0 && row_words <= PVS_ROW_WORDS_MAX);
    int32_t row_bytes = row_words * 4;
    server.phs = static_cast<uint8_t *>(hunk_allocate(row_bytes * number));
    int32_t count = 0;
    uint8_t *scan = server.pvs;
    uint32_t *destination = reinterpret_cast<uint32_t *>(server.phs);
    for (int32_t i = 0; i < loop_bound_check(number, MAP_LEAFS_MAX);
         i++, destination += row_words, scan += row_bytes) {
        memory_copy(destination, scan, static_cast<size_t>(row_bytes));
        server_phs_row_expand(destination, scan, number, row_words);

        if (i == 0) {
            continue;
        }
        for (int32_t j = 0; j < loop_bound_check(number, MAP_LEAFS_MAX); j++) {
            if ((reinterpret_cast<uint8_t *>(destination))[j >> 3] & (1 << (j & 7))) {
                count++;
            }
        }
    }
    return count;
}

static void server_phs_calculate(void) {
    assert_true(server.world_model != nullptr);
    assert_true(
        server.world_model->leafs_count > 0 && server.world_model->leafs_count <= MAP_LEAFS_MAX
    );
    console_printf("Building PHS...\n");

    int32_t number = server.world_model->leafs_count;
    int32_t row_words = (number + 31) >> 5;
    int32_t row_bytes = row_words * 4;

    int32_t vertex_count = server_pvs_build(number, row_bytes);
    int32_t count = server_phs_build(number, row_words);

    console_printf(
        "Average leafs visible / hearable / total: %i / %i / %i\n",
        vertex_count / number,
        count / number,
        number
    );
}

[[nodiscard]] static uint32_t server_model_check(const char *model_name) {
    assert_true(model_name != nullptr);
    uint8_t stack_buffer[1024]; // avoid dirtying the cache heap
    //	int len;

    uint8_t *buffer = file_stack_load(model_name, stack_buffer, sizeof(stack_buffer));
    assert_true(buffer != nullptr);
    assert_true(file_size >= 0);
    uint16_t crc = crc_block(buffer, file_size);
    //	for (len = file_size; len; len--, buf++)
    //		crc_byte_process(&crc, *buf);

    return crc;
}

static void server_buffers_initialize(void) {
    assert_true(
        server.signon_buffers_count >= 0 && server.signon_buffers_count <= SIGNON_BUFFERS_MAX
    );
    assert_true(server.state == SERVER_STATE_DEAD);
    // wipe the entire per-level structure
    memory_set(&server, 0, sizeof(server));

    server.datagram.size_max = sizeof(server.datagram_buffer);
    server.datagram.data = server.datagram_buffer;
    server.datagram.allow_overflow = true;

    server.reliable_datagram.size_max = sizeof(server.reliable_datagram_buffer);
    server.reliable_datagram.data = server.reliable_datagram_buffer;

    server.multicast.size_max = sizeof(server.multicast_buffer);
    server.multicast.data = server.multicast_buffer;

    server.master.size_max = sizeof(server.master_buffer);
    server.master.data = server.master_buffer;

    server.signon.size_max = sizeof(server.signon_buffers[0]);
    server.signon.data = server.signon_buffers[0];
    server.signon_buffers_count = 1;
}

static void server_world_models_set(void) {
    assert_true(server.world_model != nullptr);
    assert_true(progs_strings != nullptr);
    server.sound_precache[0] = progs_strings;

    server.model_precache[0] = progs_strings;
    server.model_precache[1] = server.model_name;
    server.models[1] = server.world_model;
    assert_true(server.world_model != nullptr);
    assert_true(
        server.world_model->submodels_count >= 1 && server.world_model->submodels_count < MODELS_MAX
    );
    for (int32_t i = 1; i < loop_bound_check(server.world_model->submodels_count, MAP_MODELS_MAX);
         i++) {
        server.model_precache[1 + i] = local_models[i];
        server.models[i + 1] = model_for_name(local_models[i], false);
    }
}

static void server_edicts_allocate(void) {
    assert_true(progs_edict_size > 0);
    assert_true(CLIENTS_MAX > 0 && CLIENTS_MAX < EDICTS_MAX);
    // allocate edicts
    server.edicts =
        static_cast<edict_t *>(hunk_name_allocate(EDICTS_MAX * progs_edict_size, "edicts"));

    // leave slots at start for clients only
    server.edicts_count = CLIENTS_MAX + 1;
    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        edict_t *entity = edict_from_number(i + 1);
        server_static.clients[i].edict = entity;
        //ZOID - make sure we update frags right
        server_static.clients[i].frags_old = 0;
    }
}

static void server_world_entity_set(void) {
    assert_true(server.world_model != nullptr);
    assert_true(progs_global_struct != nullptr);
    edict_t *entity = edict_from_number(0);
    entity->free = false;
    entity->v.model = progs_string_set(server.world_model->name);
    entity->v.modelindex = 1; // world model
    entity->v.solid = SOLID_BSP;
    entity->v.movetype = MOVE_TYPE_PUSH;

    progs_global_struct->mapname = progs_string_set(server.name);
    // serverflags are for cross level information (sigils)
    progs_global_struct->serverflags = static_cast<float>(server_static.server_flags);
}

static void server_level_settle(void) {
    assert_true(server.state == SERVER_STATE_ACTIVE);
    assert_true(server.signon_buffers_count >= 1);
    // run two frames to allow everything to settle
    host_frame_time = 0.1;
    server_physics();
    server_physics();

    // save movement vars
    server_move_variables_set();

    // create a baseline for more efficient communications
    server_baseline_create();
    server.signon_buffer_size[server.signon_buffers_count - 1] = server.signon.size_current;
}

static void server_player_models_check_sums_set(void) {
    assert_true(server.world_model != nullptr);
    assert_true(server.state == SERVER_STATE_DEAD);
    //check player/eyes models for hacks
    server.model_player_check_sum = server_model_check("progs/player.mdl");
    server.eyes_player_check_sum = server_model_check("progs/eyes.mdl");
}

static void server_world_model_load(const char *map_name) {
    assert_true(map_name != nullptr);
    assert_true(strlen(map_name) < sizeof(server.name));
    server.time = 1.0;

    string_copy(server.name, map_name);
    string_format(server.model_name, "maps/%s.bsp", map_name);
    server.world_model = model_for_name(server.model_name, true);
    server_phs_calculate();
}

/*
================
server_spawn_map

Change the server to a new map, taking all connected
clients along with it.

This is only called from the server_map_command() function.
================
*/
void server_spawn_map(const char *map_name) {
    assert_true(map_name != nullptr);
    assert_true(strlen(map_name) < sizeof(server.name));

    console_debug_printf("SpawnServer: %s\n", map_name);

    server_spawn_parameters_save();

    // any partially connected client will be restarted
    server_static.spawn_count++;

    server.state = SERVER_STATE_DEAD;
    model_clear_all();
    hunk_low_mark_free_to(host_hunk_level);

    server_buffers_initialize();

    string_copy(server.name, map_name);

    // load progs to get entity field count
    // which determines how big each edict is
    progs_load();

    server_edicts_allocate();

    server_world_model_load(map_name);

    // clear physics interaction links
    server_world_clear();
    server_world_models_set();
    server_player_models_check_sums_set();

    // spawn the rest of the entities on the map: precache and static commands
    // can be issued during map initialization
    server.state = SERVER_STATE_LOADING;

    server_world_entity_set();

    // run the frame start qc function to let progs check console_variables
    server_progs_start_frame();

    // load and spawn all other entities
    edict_file_load(server.world_model->entities);

    // look up some model indexes for specialized message compression
    server_model_numbers_find();

    // all spawning is completed, any further precache statements
    // or prog writes to the signon message are errors
    server.state = SERVER_STATE_ACTIVE;

    server_level_settle();

    assert_true(
        server.signon_buffers_count >= 1 && server.signon_buffers_count <= SIGNON_BUFFERS_MAX
    );
    assert_true(server.state == SERVER_STATE_ACTIVE);
    info_value_set(server_static.info, "map", server.name, SERVER_INFO_STRING_MAX);
    console_debug_printf("Server spawned.\n");
}
