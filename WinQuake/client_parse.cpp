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
// client_parse.cpp  -- parse a message received from the server

#include "quake_definitions.h"

static const char *server_connectionless_strings[] = {
    "svc_bad",
    "svc_nop",
    "svc_disconnect",
    "svc_updatestat",
    "svc_version",   // [long] server version
    "svc_setview",   // [short] entity number
    "svc_sound",     // <see code>
    "svc_time",      // [float] server time
    "svc_print",     // [string] null terminated string
    "svc_stufftext", // [string] stuffed into client's console buffer
                     // the string should be \n terminated
    "svc_setangle",  // [vec3] set the view angle to this absolute value

    "svc_serverinfo",   // [long] version
                        // [string] signon string
                        // [string]..[0]model cache [string]...[0]sounds cache
                        // [string]..[0]item cache
    "svc_lightstyle",   // [byte] [string]
    "svc_updatename",   // [byte] [string]
    "svc_updatefrags",  // [byte] [short]
    "svc_clientdata",   // <shortbits + data>
    "svc_stopsound",    // <see code>
    "svc_updatecolors", // [byte] [byte]
    "svc_particle",     // [vec3] <variable>
    "svc_damage",       // [byte] impact [byte] blood [vec3] from

    "svc_spawnstatic",
    "OBSOLETE svc_spawnbinary",
    "svc_spawnbaseline",

    "svc_temp_entity", // <variable>
    "svc_setpause",
    "svc_signonnum",
    "svc_centerprint",
    "svc_killedmonster",
    "svc_foundsecret",
    "svc_spawnstaticsound",
    "svc_intermission",
    "svc_finale",  // [string] music [string] text
    "svc_cdtrack", // [byte] track [byte] looptrack
    "svc_sellscreen",
    "svc_cutscene"
};

//=============================================================================

/*
===============
client_entity_number

This error checks and tracks the total number of entities
===============
*/
[[nodiscard]] static client_entity_t *client_entity_number(int32_t number) {
    if (number >= client_state.entities_count) {
        if (number >= EDICTS_MAX) {
            host_error_raise("CL_EntityNum: %i is an invalid number", number);
            return NULL;
        }
        assert_true(number < EDICTS_MAX);
        for (int32_t index = client_state.entities_count; index <= number; index++) {
            client_entities[index].color_map = video.color_map;
        }
        client_state.entities_count = number + 1;
    }

    assert_true(number >= 0);
    assert_true(number < array_count(client_entities));
    return &client_entities[number];
}

/*
==================
client_start_sound_packet_parse
==================
*/
static void client_start_sound_packet_parse(void) {
    int32_t field_mask = message_byte_read();

    int32_t volume;
    if (field_mask & SOUND_VOLUME) {
        volume = message_byte_read();
    } else {
        volume = DEFAULT_SOUND_PACKET_VOLUME;
    }

    float attenuation;
    if (field_mask & SOUND_ATTENUATION) {
        attenuation = static_cast<float>(message_byte_read() / 64.0);
    } else {
        attenuation = DEFAULT_SOUND_PACKET_ATTENUATION;
    }

    int32_t channel = message_short_read();
    int32_t sound_number = message_byte_read();

    int32_t entity = channel >> 3;
    channel &= 7;

    if (entity > EDICTS_MAX) {
        host_error_raise("CL_ParseStartSoundPacket: ent = %i", entity);
        return;
    }

    vector_3_t position;
    for (int32_t i = 0; i < 3; i++) {
        position[i] = message_coordinate_read();
    }

    assert_true(sound_number >= 0);
    assert_true(sound_number < array_count(client_state.sound_precache));
    sound_start(
        entity,
        channel,
        client_state.sound_precache[sound_number],
        position,
        static_cast<float>(volume / 255.0),
        attenuation
    );
}

/*
==================
client_keep_alive_message

When the client is taking a long time to load stuff, send keepalive messages
so the server doesn't disconnect.
==================
*/
// Reads the messages the server sent while the client was busy. They should all be
// nops. Returns false when the connection delivered anything else (a host error is
// raised).
[[nodiscard]] static bool client_keep_alive_messages_drain(void) {
    assert_true(network_message.size_current >= 0);
    assert_true(network_message.size_current <= NETWORK_MESSAGE_MAX);

    int32_t iteration = 0;
    for (; iteration < NETWORK_MESSAGES_PER_CALL_MAX; iteration++) {
        int32_t result = client_message_get();
        switch (result) {
            default:
                host_error_raise("CL_KeepaliveMessage: CL_GetMessage failed");
                return false;
            case 0:
                break; // nothing waiting
            case 1:
                host_error_raise("CL_KeepaliveMessage: received a message");
                return false;
            case 2:
                if (message_byte_read() != SERVER_TO_CLIENT_NO_OPERATION) {
                    host_error_raise("CL_KeepaliveMessage: datagram wasn't a nop");
                    return false;
                }
                break;
        }
        if (!result) {
            break;
        }
    }
    assert_true(iteration < NETWORK_MESSAGES_PER_CALL_MAX);
    return true;
}

static void client_keep_alive_message(void) {
    static float last_message;

    if (server.active) {
        return; // no need if server is local
    }
    if (client_static.demo_playback) {
        return;
    }

    // read messages from server, should just be nops
    assert_true(network_message.size_current >= 0);
    uint8_t old_data[8192];
    assert_true(network_message.size_current <= static_cast<int32_t>(sizeof(old_data)));
    sized_buffer_t old = network_message;
    // the returned destination is already known
    (void)memcpy(old_data, network_message.data, static_cast<size_t>(network_message.size_current));

    if (!client_keep_alive_messages_drain()) {
        return;
    }

    network_message = old;
    // the returned destination is already known
    (void)memcpy(network_message.data, old_data, static_cast<size_t>(network_message.size_current));

    // check time
    float time = static_cast<float>(system_float_time());
    if (time - last_message < 5) {
        return;
    }
    last_message = time;

    // write out a nop
    console_printf("--> client to server keepalive\n");

    message_byte_write(&client_static.message, CLIENT_TO_SERVER_NO_OPERATION);
    // a dead connection is noticed, and the client dropped, when it is next read
    (void)network_message_send(client_static.network_connection, &client_static.message);
    sized_buffer_clear(&client_static.message);
}

/*
==================
client_server_info_parse
==================
*/
// Reads the model names of the server info into names, touching the ones still in the
// cache. Returns the index after the last one, or 0 when the server sent too many.
[[nodiscard]] static int32_t client_model_names_read(char (&names)[MODELS_MAX][QUAKE_PATH_MAX]) {
    assert_true(MODELS_MAX > 1);

    // the returned destination is already known
    (void)memset(
        static_cast<void *>(client_state.model_precache), 0, sizeof(client_state.model_precache)
    );
    for (int32_t models_count = 1; models_count <= MODELS_MAX; models_count++) {
        char *string = message_string_read();
        if (!string[0]) {
            return models_count;
        }
        if (models_count == MODELS_MAX) {
            console_printf("Server sent too many model precaches\n");
            return 0;
        }
        assert_true(strlen(string) < QUAKE_PATH_MAX);
        // the returned destination is already known; the length was asserted
        string_copy(names[models_count], string);
        model_touch(string);
    }
    return MODELS_MAX + 1;
}

// Reads the sound names of the server info into names, touching the ones still in the
// cache. Returns the index after the last one, or 0 when the server sent too many.
[[nodiscard]] static int32_t client_sound_names_read(char (&names)[SOUNDS_MAX][QUAKE_PATH_MAX]) {
    assert_true(SOUNDS_MAX > 1);

    // the returned destination is already known
    (void)memset(
        static_cast<void *>(client_state.sound_precache), 0, sizeof(client_state.sound_precache)
    );
    for (int32_t sounds_count = 1; sounds_count <= SOUNDS_MAX; sounds_count++) {
        char *string = message_string_read();
        if (!string[0]) {
            return sounds_count;
        }
        if (sounds_count == SOUNDS_MAX) {
            console_printf("Server sent too many sound precaches\n");
            return 0;
        }
        assert_true(strlen(string) < QUAKE_PATH_MAX);
        // the returned destination is already known; the length was asserted
        string_copy(names[sounds_count], string);
        sound_touch(string);
    }
    return SOUNDS_MAX + 1;
}

// Reads the protocol version, the client count and the game type, allocating the
// scoreboard. Returns false when the server info is not acceptable.
[[nodiscard]] static bool client_server_info_header_parse(void) {
    assert_true(client_state.clients_max == 0);
    assert_true(client_state.scores == nullptr);

    // parse protocol version number
    int32_t version = message_long_read();
    if (version != PROTOCOL_VERSION) {
        console_printf("Server returned version %i, not %i", version, PROTOCOL_VERSION);
        return false;
    }

    // parse maxclients
    client_state.clients_max = message_byte_read();
    if (client_state.clients_max < 1 || client_state.clients_max > SCOREBOARD_MAX) {
        console_printf("Bad maxclients (%u) from server\n", client_state.clients_max);
        return false;
    }
    client_state.scores = static_cast<scoreboard_t *>(hunk_name_allocate(
        static_cast<int32_t>(
            static_cast<uint32_t>(client_state.clients_max) * sizeof(*client_state.scores)
        ),
        "scores"
    ));

    // parse gametype
    client_state.game_type = message_byte_read();
    return true;
}

// Loads the models and sounds named by the server until a cache allocation fails.
// Returns false when one is missing or a host error was raised.
[[nodiscard]] static bool client_precache_load(
    int32_t models_count,
    int32_t sounds_count,
    char (&model_precache)[MODELS_MAX][QUAKE_PATH_MAX],
    char (&sound_precache)[SOUNDS_MAX][QUAKE_PATH_MAX]
) {
    assert_true(models_count <= MODELS_MAX);
    assert_true(sounds_count <= SOUNDS_MAX);

    for (int32_t i = 1; i < models_count; i++) {
        client_state.model_precache[i] = model_for_name(model_precache[i], false);
        if (client_state.model_precache[i] == NULL) {
            console_printf("Model %s not found\n", model_precache[i]);
            return false;
        }
        client_keep_alive_message();
        if (host_error_state.pending) {
            return false;
        }
    }

    sound_precaching_begin();
    for (int32_t i = 1; i < sounds_count; i++) {
        client_state.sound_precache[i] = sound_effect_precache(sound_precache[i]);
        client_keep_alive_message();
        if (host_error_state.pending) {
            return false;
        }
    }
    sound_precaching_end();
    return true;
}

static void client_server_info_parse(void) {
    console_debug_printf("Serverinfo packet received.\n");
    //
    // wipe the client_state_t struct
    //
    client_state_clear();

    if (!client_server_info_header_parse()) {
        return;
    }

    // parse signon message
    char *string = message_string_read();
    // the returned destination is already known
    (void)strncpy(client_state.level_name, string, sizeof(client_state.level_name) - 1);

    // seperate the printfs so the server message can have a color
    console_printf(
        "\n\n\35\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36"
        "\36\36\36\36\36\36\36\36\37\n\n"
    );
    console_printf("%c%s\n", 2, string);

    //
    // first we go through and touch all of the precache data that still
    // happens to be in the cache, so precaching something else doesn't
    // needlessly purge it
    //

    // precache models
    char model_precache[MODELS_MAX][QUAKE_PATH_MAX];
    int32_t models_count = client_model_names_read(model_precache);
    if (models_count == 0) {
        return;
    }

    // precache sounds
    char sound_precache[SOUNDS_MAX][QUAKE_PATH_MAX];
    int32_t sounds_count = client_sound_names_read(sound_precache);
    if (sounds_count == 0) {
        return;
    }

    //
    // now we try to load everything else until a cache allocation fails
    //
    if (!client_precache_load(models_count, sounds_count, model_precache, sound_precache)) {
        return;
    }

    // local state
    client_entities[0].model = client_state.world_model = client_state.model_precache[1];

    render_map_new();

    hunk_check(); // make sure nothing is hurt

    noclip_angle_hack = false; // noclip is turned off at start
}

/*
==================
client_parse_update

Parse an entity update message from the server
If an entities model or origin changes from frame to frame, it must be
relinked.  Other attributes can change without relinking.
==================
*/
// Reads the model of the entity update, relinking it when it changed. Returns false when
// the model number is bad (a host error is raised).
[[nodiscard]] static bool
client_entity_model_parse(client_entity_t *entity, int32_t number, int32_t bits, bool &force_link) {
    assert_true(entity != nullptr);
    assert_true(number >= 0);

    int32_t model_number;
    if (bits & ENTITY_UPDATE_MODEL) {
        model_number = message_byte_read();
        if (model_number >= MODELS_MAX) {
            host_error_raise("CL_ParseModel: bad modnum");
            return false;
        }
    } else {
        model_number = entity->baseline.model_index;
    }

    assert_true(model_number >= 0);
    assert_true(model_number < array_count(client_state.model_precache));
    model_t *model = client_state.model_precache[model_number];
    if (model != entity->model) {
        entity->model = model;
        // automatic animation (torches, etc) can be either all together
        // or randomized
        if (model) {
            if (model->sync_type == SYNC_TYPE_RANDOM) {
                entity->sync_base = static_cast<float>(random_integer() & 0x7fff) / 0x7fff;
            } else {
                entity->sync_base = 0.0;
            }
        } else {
            force_link = true; // hack to make null model players work
        }
        if (number > 0 && number <= client_state.clients_max) {
            render_player_skin_translate(number - 1);
        }
    }
    return true;
}

// Reads the frame, color map, skin and effects of the entity update.
static void client_entity_appearance_parse(client_entity_t *entity, int32_t number, int32_t bits) {
    assert_true(entity != nullptr);
    assert_true(number >= 0);

    if (bits & ENTITY_UPDATE_FRAME) {
        entity->frame = message_byte_read();
    } else {
        entity->frame = entity->baseline.frame;
    }

    int32_t color_map;
    if (bits & ENTITY_UPDATE_COLOR_MAP) {
        color_map = message_byte_read();
    } else {
        color_map = entity->baseline.color_map;
    }
    if (!color_map) {
        entity->color_map = video.color_map;
    } else {
        if (color_map > client_state.clients_max) {
            system_error("i >= cl.maxclients");
        }
        entity->color_map = client_state.scores[color_map - 1].translations;
    }

    int32_t skin;
    if (bits & ENTITY_UPDATE_SKIN) {
        skin = message_byte_read();
    } else {
        skin = entity->baseline.skin;
    }
    if (skin != entity->skin_number) {
        entity->skin_number = skin;
        if (number > 0 && number <= client_state.clients_max) {
            render_player_skin_translate(number - 1);
        }
    }

    if (bits & ENTITY_UPDATE_EFFECTS) {
        entity->effects = message_byte_read();
    } else {
        entity->effects = entity->baseline.effects;
    }
}

// Reads the origin and angles of the entity update, shifting the known values for
// interpolation.
static void client_entity_position_parse(client_entity_t *entity, int32_t bits) {
    assert_true(entity != nullptr);
    assert_true(bits >= 0);

    // shift the known values for interpolation
    vector_copy(entity->message_origins[0], entity->message_origins[1]);
    vector_copy(entity->message_angles[0], entity->message_angles[1]);

    if (bits & ENTITY_UPDATE_ORIGIN_1) {
        entity->message_origins[0][0] = message_coordinate_read();
    } else {
        entity->message_origins[0][0] = entity->baseline.origin[0];
    }
    if (bits & ENTITY_UPDATE_ANGLE_1) {
        entity->message_angles[0][0] = message_angle_read();
    } else {
        entity->message_angles[0][0] = entity->baseline.angles[0];
    }

    if (bits & ENTITY_UPDATE_ORIGIN_2) {
        entity->message_origins[0][1] = message_coordinate_read();
    } else {
        entity->message_origins[0][1] = entity->baseline.origin[1];
    }
    if (bits & ENTITY_UPDATE_ANGLE_2) {
        entity->message_angles[0][1] = message_angle_read();
    } else {
        entity->message_angles[0][1] = entity->baseline.angles[1];
    }

    if (bits & ENTITY_UPDATE_ORIGIN_3) {
        entity->message_origins[0][2] = message_coordinate_read();
    } else {
        entity->message_origins[0][2] = entity->baseline.origin[2];
    }
    if (bits & ENTITY_UPDATE_ANGLE_3) {
        entity->message_angles[0][2] = message_angle_read();
    } else {
        entity->message_angles[0][2] = entity->baseline.angles[2];
    }
}

static void client_parse_update(int32_t bits) {
    static int32_t bit_counts[16];

    if (client_static.signon == SIGNONS - 1) { // first update is the final signon stage
        client_static.signon = SIGNONS;
        client_signon_reply();
    }

    if (bits & ENTITY_UPDATE_MORE_BITS) {
        int32_t more_bits = message_byte_read();
        bits |= (more_bits << 8);
    }

    int32_t number;
    if (bits & ENTITY_UPDATE_LONG_ENTITY) {
        number = message_short_read();
    } else {
        number = message_byte_read();
    }

    client_entity_t *entity = client_entity_number(number);
    if (host_error_state.pending) {
        return;
    }

    for (int32_t i = 0; i < 16; i++) {
        if (bits & (1 << i)) {
            bit_counts[i]++;
        }
    }

    // no previous frame to lerp from
    bool force_link = !float_is_exactly(entity->message_time, client_state.message_time[1]);

    entity->message_time = client_state.message_time[0];

    if (!client_entity_model_parse(entity, number, bits, force_link)) {
        return;
    }

    client_entity_appearance_parse(entity, number, bits);

    client_entity_position_parse(entity, bits);

    if (bits & ENTITY_UPDATE_NO_INTERPOLATION) {
        entity->force_link = true;
    }

    if (force_link) { // didn't have an update last message
        vector_copy(entity->message_origins[0], entity->message_origins[1]);
        vector_copy(entity->message_origins[0], entity->origin);
        vector_copy(entity->message_angles[0], entity->message_angles[1]);
        vector_copy(entity->message_angles[0], entity->angles);
        entity->force_link = true;
    }
}

/*
==================
client_baseline_parse
==================
*/
static void client_baseline_parse(client_entity_t *entity) {
    assert_true(
        (entity >= client_entities && entity < client_entities + EDICTS_MAX) ||
        (entity >= client_static_entities && entity < client_static_entities + STATIC_ENTITIES_MAX)
    );

    assert_true(entity != nullptr);

    entity->baseline.model_index = message_byte_read();
    entity->baseline.frame = message_byte_read();
    entity->baseline.color_map = message_byte_read();
    entity->baseline.skin = message_byte_read();
    for (int32_t i = 0; i < 3; i++) {
        entity->baseline.origin[i] = message_coordinate_read();
        entity->baseline.angles[i] = message_angle_read();
    }
}

/*
==================
client_data_parse

Server information pertaining to this client only
==================
*/
// Sets a statistic of the client, redrawing the status bar when it changed.
static void client_statistic_set(int32_t index, int32_t value) {
    assert_true(index >= 0);
    assert_true(index < CLIENT_STATS_MAX);

    if (client_state.stats[index] != value) {
        client_state.stats[index] = value;
        status_bar_changed();
    }
}

// Reads the view height, pitch, punch angles and velocity of the client data.
static void client_data_view_parse(int32_t bits) {
    assert_true(bits >= 0);
    assert_true(client_static.signon >= 0);

    if (bits & CLIENT_DATA_VIEW_HEIGHT) {
        client_state.view_height = static_cast<float>(message_char_read());
    } else {
        client_state.view_height = DEFAULT_VIEW_HEIGHT;
    }

    if (bits & CLIENT_DATA_IDEAL_PITCH) {
        client_state.idealpitch = static_cast<float>(message_char_read());
    } else {
        client_state.idealpitch = 0;
    }

    vector_copy(client_state.message_velocity[0], client_state.message_velocity[1]);
    for (int32_t i = 0; i < 3; i++) {
        if (bits & (CLIENT_DATA_PUNCH_1 << i)) {
            client_state.punch_angle[i] = static_cast<vector_component_t>(message_char_read());
        } else {
            client_state.punch_angle[i] = 0;
        }
        if (bits & (CLIENT_DATA_VELOCITY_1 << i)) {
            client_state.message_velocity[0][i] =
                static_cast<vector_component_t>(message_char_read() * 16);
        } else {
            client_state.message_velocity[0][i] = 0;
        }
    }
}

// Reads the item bits, flashing the ones that were just picked up.
static void client_items_parse(void) {
    assert_true(client_state.time >= 0);
    assert_true(client_static.signon >= 0);

    // [always sent]	if (bits & CLIENT_DATA_ITEMS)
    int32_t items = message_long_read();

    if (client_state.items != items) { // set flash times
        status_bar_changed();
        for (int32_t j = 0; j < 32; j++) {
            if ((items & (1 << j)) && !(client_state.items & (1 << j))) {
                client_state.item_get_time[j] = static_cast<float>(client_state.time);
            }
        }
        client_state.items = items;
    }
}

// Reads the weapon frame, armor, weapon, health and ammo of the client data.
static void client_data_statistics_parse(int32_t bits) {
    assert_true(bits >= 0);
    assert_true(client_static.signon >= 0);

    client_state.on_ground = (bits & CLIENT_DATA_ON_GROUND) != 0;
    client_state.in_water = (bits & CLIENT_DATA_IN_WATER) != 0;

    if (bits & CLIENT_DATA_WEAPON_FRAME) {
        client_state.stats[STATISTIC_WEAPON_FRAME] = message_byte_read();
    } else {
        client_state.stats[STATISTIC_WEAPON_FRAME] = 0;
    }

    client_statistic_set(STATISTIC_ARMOR, (bits & CLIENT_DATA_ARMOR) ? message_byte_read() : 0);

    client_statistic_set(STATISTIC_WEAPON, (bits & CLIENT_DATA_WEAPON) ? message_byte_read() : 0);

    client_statistic_set(STATISTIC_HEALTH, message_short_read());

    client_statistic_set(STATISTIC_AMMO, message_byte_read());

    for (int32_t i = 0; i < 4; i++) {
        client_statistic_set(STATISTIC_SHELLS + i, message_byte_read());
    }

    int32_t active_weapon = message_byte_read();

    if (standard_quake) {
        client_statistic_set(STATISTIC_ACTIVE_WEAPON, active_weapon);
    } else {
        client_statistic_set(STATISTIC_ACTIVE_WEAPON, 1 << active_weapon);
    }
}

static void client_data_parse(int32_t bits) {
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_CONNECTED);
    assert_true(client_static.signon >= 0);

    client_data_view_parse(bits);

    client_items_parse();

    client_data_statistics_parse(bits);
}

/*
=====================
client_translation_new
=====================
*/
void client_translation_new(int32_t slot) {
    assert_true(slot >= 0);
    assert_true(slot < client_state.clients_max);

    if (slot > client_state.clients_max) {
        system_error("CL_NewTranslation: slot > cl.maxclients");
    }
    uint8_t *destination = client_state.scores[slot].translations;
    uint8_t *source = video.color_map;
    // the returned destination is already known
    (void)memcpy(destination, video.color_map, sizeof(client_state.scores[slot].translations));
    int32_t top = client_state.scores[slot].colors & 0xf0;
    int32_t bottom = (client_state.scores[slot].colors & 15) << 4;
    render_player_skin_translate(slot);

    for (int32_t i = 0; i < VIDEO_GRADES; i++, destination += 256, source += 256) {
        if (top < 128) { // the artists made some backwards ranges.  sigh.
            // the returned destination is already known
            (void)memcpy(destination + TOP_RANGE, source + top, 16);
        } else {
            for (int32_t j = 0; j < 16; j++) {
                destination[TOP_RANGE + j] = source[top + 15 - j];
            }
        }

        if (bottom < 128) {
            // the returned destination is already known
            (void)memcpy(destination + BOTTOM_RANGE, source + bottom, 16);
        } else {
            for (int32_t j = 0; j < 16; j++) {
                destination[BOTTOM_RANGE + j] = source[bottom + 15 - j];
            }
        }
    }
}

/*
=====================
client_static_parse
=====================
*/
static void client_static_parse(void) {
    int32_t i = client_state.static_entities_count;
    if (i >= STATIC_ENTITIES_MAX) {
        host_error_raise("Too many static entities");
        return;
    }
    assert_true(i >= 0);
    assert_true(i < array_count(client_static_entities));
    client_entity_t *entity = &client_static_entities[i];
    client_state.static_entities_count++;
    client_baseline_parse(entity);

    // copy it to the current state
    entity->model = client_state.model_precache[entity->baseline.model_index];
    entity->frame = entity->baseline.frame;
    entity->color_map = video.color_map;
    entity->skin_number = entity->baseline.skin;
    entity->effects = entity->baseline.effects;

    vector_copy(entity->baseline.origin, entity->origin);
    vector_copy(entity->baseline.angles, entity->angles);
    render_entity_fragments_add(entity);
}

/*
===================
client_static_sound_parse
===================
*/
static void client_static_sound_parse(void) {
    vector_3_t origin_2;
    for (int32_t i = 0; i < 3; i++) {
        origin_2[i] = message_coordinate_read();
    }
    int32_t sound_number = message_byte_read();
    int32_t volume = message_byte_read();
    int32_t attenuation = message_byte_read();

    assert_true(sound_number >= 0);
    assert_true(sound_number < array_count(client_state.sound_precache));
    sound_static_start(
        client_state.sound_precache[sound_number],
        origin_2,
        static_cast<float>(volume),
        static_cast<float>(attenuation)
    );
}

static void client_network_show(const char *x) {
    assert_true(x != nullptr);
    assert_true(message_read_position <= network_message.size_current);

    if (client_show_network.integer == 2) {
        console_printf("%3i:%s\n", message_read_position - 1, x);
    }
}

// Shows the name of server command cmd. Like the old SHOWNET macro, the name
// table is only read when client_show_network is 2; a command past the table shows as
// "bad".
static void client_network_command_show(int32_t command) {
    assert_true(message_read_position >= 1);
    assert_true(message_read_position <= network_message.size_current);

    if (client_show_network.integer == 2) {
        bool known = command >= 0 &&
                     static_cast<size_t>(command) < sizeof(server_connectionless_strings) /
                                                        sizeof(server_connectionless_strings[0]);
        client_network_show(known ? server_connectionless_strings[command] : "bad");
    }
}

// What a family of server commands did with a command.
typedef enum {
    CLIENT_COMMAND_RESULT_UNKNOWN, // not a command of this family
    CLIENT_COMMAND_RESULT_DONE,    // handled, parse the next command
    CLIENT_COMMAND_RESULT_STOP     // handled, stop parsing the message
} client_command_result_t;

// Server commands that carry the state of the game: time, client data, signon,
// statistics, pause, music and the intermission screens.
[[nodiscard]] static client_command_result_t client_command_state_parse(int32_t command) {
    assert_true(command >= 0);
    assert_true(command < 128);

    switch (command) {
        default:
            return CLIENT_COMMAND_RESULT_UNKNOWN;

        case SERVER_TO_CLIENT_NO_OPERATION:
            //			console_printf ("SERVER_TO_CLIENT_NO_OPERATION\n");
            break;

        case SERVER_TO_CLIENT_TIME:
            client_state.message_time[1] = client_state.message_time[0];
            client_state.message_time[0] = static_cast<double>(message_float_read());
            break;

        case SERVER_TO_CLIENT_CLIENT_DATA:
            client_data_parse(message_short_read());
            break;

        case SERVER_TO_CLIENT_VERSION: {
            int32_t version = message_long_read();
            if (version != PROTOCOL_VERSION) {
                host_error_raise(
                    "CL_ParseServerMessage: Server is protocol %i instead of %i\n",
                    version,
                    PROTOCOL_VERSION
                );
                return CLIENT_COMMAND_RESULT_STOP;
            }
        } break;

        case SERVER_TO_CLIENT_DISCONNECT:
            host_game_end("Server disconnected\n");
            return CLIENT_COMMAND_RESULT_STOP;

        case SERVER_TO_CLIENT_SERVER_INFO:
            client_server_info_parse();
            if (host_error_state.pending) {
                return CLIENT_COMMAND_RESULT_STOP;
            }
            video.recalculate_refresh_definition = 1; // leave intermission full screen
            break;
    }
    return CLIENT_COMMAND_RESULT_DONE;
}

// Server commands that carry the progress of the game: pause, signon, statistics and music.
[[nodiscard]] static client_command_result_t client_command_progress_parse(int32_t command) {
    assert_true(command >= 0);
    assert_true(command < 128);

    switch (command) {
        default:
            return CLIENT_COMMAND_RESULT_UNKNOWN;

        case SERVER_TO_CLIENT_SET_PAUSE: {
            client_state.paused = (message_byte_read() != 0);

            if (client_state.paused) {
                cd_audio_pause();
            } else {
                cd_audio_resume();
            }
        } break;

        case SERVER_TO_CLIENT_SIGNON_NUMBER: {
            int32_t signon = message_byte_read();
            if (signon <= client_static.signon) {
                host_error_raise("Received signon %i when at %i", signon, client_static.signon);
                return CLIENT_COMMAND_RESULT_STOP;
            }
            client_static.signon = signon;
            client_signon_reply();
        } break;

        case SERVER_TO_CLIENT_KILLED_MONSTER:
            client_state.stats[STATISTIC_MONSTERS]++;
            break;

        case SERVER_TO_CLIENT_FOUND_SECRET:
            client_state.stats[STATISTIC_SECRETS]++;
            break;

        case SERVER_TO_CLIENT_UPDATE_STAT: {
            int32_t index = message_byte_read();
            if (index < 0 || index >= CLIENT_STATS_MAX) {
                system_error("svc_updatestat: %i is invalid", index);
            }
            client_state.stats[index] = message_long_read();
        } break;

        case SERVER_TO_CLIENT_CD_TRACK:
            client_state.cd_track = message_byte_read();
            client_state.loop_track = message_byte_read();
            if ((client_static.demo_playback || client_static.demo_recording) &&
                (client_static.force_track != -1)) {
                cd_audio_play(static_cast<uint8_t>(client_static.force_track), true);
            } else {
                cd_audio_play(static_cast<uint8_t>(client_state.cd_track), true);
            }
            break;
    }
    return CLIENT_COMMAND_RESULT_DONE;
}

// Server commands that switch the screen: the intermission, finale and cutscene.
[[nodiscard]] static client_command_result_t client_command_screen_parse(int32_t command) {
    assert_true(command >= 0);
    assert_true(command < 128);

    switch (command) {
        default:
            return CLIENT_COMMAND_RESULT_UNKNOWN;

        case SERVER_TO_CLIENT_INTERMISSION:
            client_state.intermission = 1;
            client_state.completed_time = static_cast<int32_t>(client_state.time);
            video.recalculate_refresh_definition = 1; // go to full screen
            break;

        case SERVER_TO_CLIENT_FINALE:
            client_state.intermission = 2;
            client_state.completed_time = static_cast<int32_t>(client_state.time);
            video.recalculate_refresh_definition = 1; // go to full screen
            screen_center_print(message_string_read());
            break;

        case SERVER_TO_CLIENT_CUTSCENE:
            client_state.intermission = 3;
            client_state.completed_time = static_cast<int32_t>(client_state.time);
            video.recalculate_refresh_definition = 1; // go to full screen
            screen_center_print(message_string_read());
            break;

        case SERVER_TO_CLIENT_SELL_SCREEN:
            command_string_execute("help", COMMAND_SOURCE_COMMAND);
            if (host_error_state.pending) {
                return CLIENT_COMMAND_RESULT_STOP;
            }
            break;
    }
    return CLIENT_COMMAND_RESULT_DONE;
}

// Server commands that carry text and the scoreboard: prints, stuffed commands, light
// styles and player names, frags and colors.
[[nodiscard]] static client_command_result_t client_command_text_parse(int32_t command) {
    assert_true(command >= 0);
    assert_true(command < 128);

    switch (command) {
        default:
            return CLIENT_COMMAND_RESULT_UNKNOWN;

        case SERVER_TO_CLIENT_PRINT:
            console_printf("%s", message_string_read());
            break;

        case SERVER_TO_CLIENT_CENTER_PRINT:
            screen_center_print(message_string_read());
            break;

        case SERVER_TO_CLIENT_STUFF_TEXT:
            command_buffer_text_add(message_string_read());
            break;

        case SERVER_TO_CLIENT_LIGHT_STYLE: {
            int32_t style = message_byte_read();
            if (style >= LIGHT_STYLES_MAX) {
                system_error("svc_lightstyle > MAX_LIGHTSTYLES");
            }
            assert_true(style >= 0);
            assert_true(style < array_count(client_light_style));
            string_copy(client_light_style[style].map, message_string_read());
            client_light_style[style].length = string_length(client_light_style[style].map);
        } break;
    }
    return CLIENT_COMMAND_RESULT_DONE;
}

// Server commands that update the scoreboard: player names, frags and colors.
[[nodiscard]] static client_command_result_t client_command_scoreboard_parse(int32_t command) {
    assert_true(command >= 0);
    assert_true(command < 128);

    switch (command) {
        default:
            return CLIENT_COMMAND_RESULT_UNKNOWN;

        case SERVER_TO_CLIENT_UPDATE_NAME: {
            status_bar_changed();
            int32_t slot = message_byte_read();
            if (slot >= client_state.clients_max) {
                host_error_raise("CL_ParseServerMessage: svc_updatename > MAX_SCOREBOARD");
                return CLIENT_COMMAND_RESULT_STOP;
            }
            // the returned destination is already known; the length was asserted
            string_copy(client_state.scores[slot].name, message_string_read());
        } break;

        case SERVER_TO_CLIENT_UPDATE_FRAGS: {
            status_bar_changed();
            int32_t slot = message_byte_read();
            if (slot >= client_state.clients_max) {
                host_error_raise("CL_ParseServerMessage: svc_updatefrags > MAX_SCOREBOARD");
                return CLIENT_COMMAND_RESULT_STOP;
            }
            client_state.scores[slot].frags = message_short_read();
        } break;

        case SERVER_TO_CLIENT_UPDATE_COLORS: {
            status_bar_changed();
            int32_t slot = message_byte_read();
            if (slot >= client_state.clients_max) {
                host_error_raise("CL_ParseServerMessage: svc_updatecolors > MAX_SCOREBOARD");
                return CLIENT_COMMAND_RESULT_STOP;
            }
            client_state.scores[slot].colors = message_byte_read();
            client_translation_new(slot);
        } break;
    }
    return CLIENT_COMMAND_RESULT_DONE;
}

// Server commands that carry the world: damage, view, sounds, particles and entities.
[[nodiscard]] static client_command_result_t client_command_world_parse(int32_t command) {
    assert_true(command >= 0);
    assert_true(command < 128);

    switch (command) {
        default:
            return CLIENT_COMMAND_RESULT_UNKNOWN;

        case SERVER_TO_CLIENT_DAMAGE:
            view_damage_parse();
            break;

        case SERVER_TO_CLIENT_SET_ANGLE:
            for (int32_t i = 0; i < 3; i++) {
                client_state.view_angles[i] = message_angle_read();
            }
            break;

        case SERVER_TO_CLIENT_SET_VIEW:
            client_state.view_entity = message_short_read();
            break;

        case SERVER_TO_CLIENT_SOUND:
            client_start_sound_packet_parse();
            if (host_error_state.pending) {
                return CLIENT_COMMAND_RESULT_STOP;
            }
            break;

        case SERVER_TO_CLIENT_STOP_SOUND: {
            int32_t channel = message_short_read();
            sound_stop(channel >> 3, channel & 7);
        } break;
    }
    return CLIENT_COMMAND_RESULT_DONE;
}

// Server commands that spawn things: particles, baselines, static entities and sounds.
[[nodiscard]] static client_command_result_t client_command_entity_parse(int32_t command) {
    assert_true(command >= 0);
    assert_true(command < 128);

    switch (command) {
        default:
            return CLIENT_COMMAND_RESULT_UNKNOWN;

        case SERVER_TO_CLIENT_PARTICLE:
            render_particle_effect_parse();
            break;

        case SERVER_TO_CLIENT_SPAWN_BASELINE: {
            int32_t number = message_short_read();
            // must use client_entity_number() to force client_state.entities_count up
            client_entity_t *baseline_entity = client_entity_number(number);
            if (host_error_state.pending) {
                return CLIENT_COMMAND_RESULT_STOP;
            }
            client_baseline_parse(baseline_entity);
        } break;

        case SERVER_TO_CLIENT_SPAWN_STATIC:
            client_static_parse();
            if (host_error_state.pending) {
                return CLIENT_COMMAND_RESULT_STOP;
            }
            break;

        case SERVER_TO_CLIENT_TEMPORARY_ENTITY:
            client_temporary_entity_parse();
            break;

        case SERVER_TO_CLIENT_SPAWN_STATIC_SOUND:
            client_static_sound_parse();
            break;
    }
    return CLIENT_COMMAND_RESULT_DONE;
}

// Parses one server command. The families have disjoint commands, so each is asked in
// turn. Returns false when parsing the message must stop.
[[nodiscard]] static bool client_command_parse(int32_t command) {
    assert_true(command >= 0);
    assert_true(command < 128);

    client_command_result_t result = client_command_state_parse(command);
    if (result == CLIENT_COMMAND_RESULT_UNKNOWN) {
        result = client_command_progress_parse(command);
    }
    if (result == CLIENT_COMMAND_RESULT_UNKNOWN) {
        result = client_command_screen_parse(command);
    }
    if (result == CLIENT_COMMAND_RESULT_UNKNOWN) {
        result = client_command_text_parse(command);
    }
    if (result == CLIENT_COMMAND_RESULT_UNKNOWN) {
        result = client_command_scoreboard_parse(command);
    }
    if (result == CLIENT_COMMAND_RESULT_UNKNOWN) {
        result = client_command_world_parse(command);
    }
    if (result == CLIENT_COMMAND_RESULT_UNKNOWN) {
        result = client_command_entity_parse(command);
    }
    if (result == CLIENT_COMMAND_RESULT_UNKNOWN) {
        host_error_raise("CL_ParseServerMessage: Illegible server message\n");
        return false;
    }
    return result == CLIENT_COMMAND_RESULT_DONE;
}

/*
=====================
client_server_message_parse
=====================
*/
void client_server_message_parse(void) {
    //
    // if recording demos, copy the message out
    //
    if (client_show_network.integer == 1) {
        console_printf("%i ", network_message.size_current);
    } else if (client_show_network.integer == 2) {
        console_printf("------------------\n");
    }

    client_state.on_ground = false; // unless the server says otherwise
                                    //
                                    // parse the message
                                    //
    message_reading_begin();

    // every command takes at least its command byte out of the message
    constexpr uint32_t COMMANDS_PER_MESSAGE_MAX = NETWORK_MESSAGE_MAX + 1;
    for (uint32_t iteration = 0; iteration < COMMANDS_PER_MESSAGE_MAX; iteration++) {
        if (message_bad_read) {
            host_error_raise("CL_ParseServerMessage: Bad server message");
            return;
        }

        int32_t command = message_byte_read();

        if (command == -1) {
            client_network_show("END OF MESSAGE");
            return; // end of message
        }

        // if the high bit of the command byte is set, it is a fast update
        if (command & 128) {
            client_network_show("fast update");
            client_parse_update(command & 127);
            if (host_error_state.pending) {
                return;
            }
            continue;
        }

        client_network_command_show(command);

        // other commands
        if (!client_command_parse(command)) {
            return;
        }
    }
    system_error("client_server_message_parse: message has more commands than bytes");
}
