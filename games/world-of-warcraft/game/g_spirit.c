#include "g_wow_local.h"

#include <math.h>
#include <string.h>

#define WOW_SPIRIT_ALLIANCE 1u
#define WOW_SPIRIT_HORDE 2u
#define WOW_SPIRIT_RECLAIM_RANGE 5.0f

/* IDs with conflicting faction associations are intentionally omitted. */
static uint16_t const wow_spirit_neutral_graveyards[] = {
    4, 31, 35, 36, 39, 70, 92, 99, 109, 129, 169, 209,
    229, 329, 369, 389, 409, 429, 449, 450, 469, 489, 510, 511,
    529, 589, 609, 630, 633, 634, 635, 636, 669, 670, 671, 689,
    809, 810, 829, 830, 849, 869, 891, 892, 894, 896, 897, 909,
    910, 911, 912, 913, 914, 915, 916, 917, 918, 921, 922, 923,
    924, 925, 926, 927, 930, 942, 943, 944, 945, 946, 947, 948,
    949, 950, 951, 952, 953, 954, 955, 956, 957, 958, 959, 960,
    961, 962, 963, 964, 965, 966, 967, 968, 969, 972, 973, 974,
    975, 976, 977, 978, 979, 980, 981, 982, 983, 984, 985, 986,
    987, 988, 989, 990, 991, 992, 993, 994, 995, 999, 1000, 1001,
    1002, 1003, 1004, 1005, 1006, 1007, 1008, 1009, 1010, 1011, 1012, 1013,
    1014, 1015, 1016, 1017, 1018, 1019, 1020, 1021, 1022, 1023, 1024, 1025,
    1026, 1027, 1028, 1029, 1030, 1031, 1032, 1033, 1034, 1035, 1037, 1038,
    1039, 1040, 1041, 1042, 1044, 1045, 1046, 1051, 1052, 1053, 1054, 1055,
    1056, 1057, 1058, 1059, 1060, 1061, 1062, 1063, 1064, 1065, 1066, 1067,
    1068, 1069, 1070, 1072, 1073, 1074, 1075, 1076, 1077, 1078, 1079, 1080,
    1081, 1082, 1083, 1084, 1085, 1086, 1087, 1088, 1089, 1090, 1091, 1092,
    1093, 1094, 1095, 1096, 1097, 1098, 1099, 1100, 1101, 1102, 1134, 1135,
    1136, 1137, 1138, 1139, 1140, 1141, 1142, 1143, 1144, 1145, 1146, 1147,
    1148, 1149, 1150, 1151, 1152, 1153, 1154, 1155, 1156, 1157, 1158, 1159,
    1160, 1161, 1162, 1163, 1164, 1165, 1166, 1167, 1168, 1169, 1170, 1171,
    1172, 1173, 1174, 1175, 1176, 1177, 1178, 1179, 1180, 1181, 1182, 1183,
    1184, 1185, 1186, 1187, 1188, 1189, 1190, 1191, 1192, 1193, 1194, 1195,
    1196, 1197, 1198, 1199, 1200, 1201, 1202, 1203, 1204, 1205, 1206, 1207,
    1208, 1209, 1210, 1211, 1212, 1213, 1214, 1215, 1216, 1217, 1218, 1219,
    1220, 1221, 1222, 1223, 1224, 1225, 1226, 1227, 1228, 1229, 1230, 1231,
    1232, 1233, 1234, 1235, 1236, 1237, 1238, 1239, 1241, 1242, 1243, 1244,
    1247, 1249, 1250, 1251, 1252, 1254, 1255, 1256, 1257, 1264, 1265, 1266,
    1267, 1268, 1269, 1270, 1272, 1273, 1274, 1276, 1277, 1278, 1279, 1280,
    1281, 1282, 1283, 1284, 1285, 1286, 1287, 1288, 1290, 1291, 1292, 1293,
    1298, 1300, 1301, 1302, 1303, 1304, 1305, 1306, 1307, 1310, 1311, 1312,
    1313, 1314, 1318, 1319, 1320, 1323, 1325, 1328, 1329, 1330, 1333, 1334,
    1336, 1337, 1341, 1342, 1343, 1344, 1345, 1352, 1353, 1354, 1355, 1356,
    1357, 1358, 1359, 1360, 1369, 1370, 1371, 1372, 1376, 1379, 1381, 1383,
    1384, 1385, 1387, 1388, 1391, 1393, 1394, 1395, 1396, 1397, 1398, 1400,
    1401, 1402, 1403, 1404, 1405, 1407, 1408, 1411, 1416, 1417, 1418, 1419,
    1420, 1421, 1422, 1423, 1424, 1425, 1426, 1427, 1428, 1429, 1430, 1431,
    1432, 1433, 1434, 1436, 1437, 1438, 1439, 1440, 1441, 1442, 1443, 1444,
    1445, 1446, 1447, 1448, 1449, 1450, 1451, 1452, 1453, 1454, 1455, 1456,
    1457, 1458, 1459, 1460, 1461, 1462, 1463, 1464, 1465, 1466, 1467, 1468,
    1469, 1470, 1472, 1473, 1474, 1478, 1682,
};

static uint16_t const wow_spirit_alliance_graveyards[] = {
    2, 3, 6, 90, 93, 100, 105, 149, 189, 349, 509, 611,
    729, 751, 769, 771, 852, 890, 895, 898, 920, 933, 1043, 1048,
    1049, 1240, 1253, 1261, 1275, 1308, 1316, 1321, 1326, 1332, 1380, 1392,
    1409,
};

static uint16_t const wow_spirit_horde_graveyards[] = {
    34, 89, 94, 96, 97, 98, 103, 289, 310, 569, 610, 631,
    649, 709, 749, 750, 770, 772, 789, 851, 889, 893, 899, 919,
    934, 1047, 1050, 1248, 1262, 1271, 1289, 1309, 1315, 1317, 1322, 1324,
    1331,
};

static bool Wow_SpiritContains(uint16_t const *ids, size_t count, uint32_t id) {
    size_t low = 0;
    size_t high = count;
    if (id > UINT16_MAX) return false;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (ids[mid] == id) return true;
        if (ids[mid] < id) low = mid + 1;
        else high = mid;
    }
    return false;
}

static uint32_t Wow_SpiritFaction(uint8_t race_id) {
    switch (race_id) {
        case 1: case 3: case 4: case 7: return WOW_SPIRIT_ALLIANCE;
        case 2: case 5: case 6: case 8: return WOW_SPIRIT_HORDE;
        default: return 0;
    }
}

static bool Wow_SpiritSafeLocationAllowed(uint32_t id, uint32_t faction) {
    if (Wow_SpiritContains(wow_spirit_neutral_graveyards,
                           sizeof(wow_spirit_neutral_graveyards) / sizeof(wow_spirit_neutral_graveyards[0]), id))
        return true;
    if (faction == WOW_SPIRIT_ALLIANCE)
        return Wow_SpiritContains(wow_spirit_alliance_graveyards,
                                  sizeof(wow_spirit_alliance_graveyards) /
                                      sizeof(wow_spirit_alliance_graveyards[0]), id);
    if (faction == WOW_SPIRIT_HORDE)
        return Wow_SpiritContains(wow_spirit_horde_graveyards,
                                  sizeof(wow_spirit_horde_graveyards) /
                                      sizeof(wow_spirit_horde_graveyards[0]), id);
    return false;
}

static bool Wow_SpiritMapIsPvp(uint32_t map_id) {
    static uint32_t const maps[] = { 30, 489, 529 };
    size_t i;
    for (i = 0; i < sizeof(maps) / sizeof(maps[0]); ++i) {
        if (maps[i] == map_id) return true;
    }
    return false;
}

static bool Wow_SpiritFindGraveyard(edict_t const *player, uint32_t faction, vec3_t *result) {
    uint32_t count;
    uint32_t i;
    float best_distance = HUGE_VALF;
    bool found = false;
    if (Wow_SpiritMapIsPvp(CM_WowGetMapId())) return false;
    count = CM_WowGetAllSpawnCount();
    for (i = 0; i < count; ++i) {
        uint32_t id = CM_WowSafeLocationID(i);
        vec3_t const *position = CM_WowGetSpawnPos(i);
        float dx, dy, distance;
        if (!id || !position || !Wow_SpiritSafeLocationAllowed(id, faction)) continue;
        if (!isfinite(position->x) || !isfinite(position->y) || !isfinite(position->z)) continue;
        dx = position->x - player->s.origin.x;
        dy = position->y - player->s.origin.y;
        distance = dx * dx + dy * dy;
        if (distance < best_distance) {
            best_distance = distance;
            *result = *position;
            found = true;
        }
    }
    return found;
}

void Wow_PlayerDied(edict_t *player) {
    wowClient_t *client;
    wowEntityLocal_t *local;
    if (player == NULL || !player->inuse || player->client == NULL || player->s.number >= MAX_CLIENTS) return;
    client = (wowClient_t *)player->client;
    local = Wow_EntityLocal(player);
    if (local == NULL) return;
    local->cast_spell = SPELL_NONE;
    local->cast_duration = 0;
    local->cast_remaining = 0;
    local->cast_release_time = 0;
    local->cast_target = 0;
    local->bandage_ticks = 0;
    local->bandage_tick_ms = 0;
    local->death_time = 0;
    local->loot_anim_timer = 0;
    local->loot_count = 0;
    local->loot_copper = 0;
    client->loot_target = 0;
    client->loot_generation = 0;
    client->loot_snap_count = 0;
    memset(client->loot_snap, 0, sizeof(client->loot_snap));
    Wow_CancelCraft(client);
    Wow_ConsumableInterrupt(player);
}

bool Wow_ReleaseSpirit(edict_t *player) {
    wowClient_t *client;
    wowEntityLocal_t *local;
    wowEntityLocal_t *body_local;
    edict_t *body;
    vec3_t graveyard;
    uint32_t faction;
    uint32_t body_number;
    uint64_t body_serial;
    if (player == NULL || !player->inuse || player->client == NULL || player->s.number >= MAX_CLIENTS) return false;
    client = (wowClient_t *)player->client;
    local = Wow_EntityLocal(player);
    if (local == NULL || !local->dead || local->health != 0 || client->body != NULL) return false;
    faction = Wow_SpiritFaction(client->race_id);
    if (!faction || !Wow_SpiritFindGraveyard(player, faction, &graveyard)) return false;
    body = Wow_Spawn();
    if (body == NULL) return false;
    body_number = body->s.number;
    body_serial = Wow_EntityLocal(body)->spawn_serial;
    body->s = player->s;
    body->s.number = body_number;
    body->s.flags |= EF_NOT_SELECTABLE;
    body->s.flags &= ~(EF_HOVER_HEALTH | EF_UNIT | EF_HOSTILE | EF_ALLIED | EF_NEUTRAL);
    body->client = NULL;
    body->svflags = 0;
    body_local = Wow_EntityLocal(body);
    memset(body_local, 0, sizeof(*body_local));
    body_local->spawn_serial = body_serial;
    body_local->display_id = local->display_id;
    body_local->animation = local->animation;
    body_local->currentmove = NULL;
    body_local->dead = true;
    body_local->corpse_owner = player->s.number;
    if (body_local->animation && body_local->animation->interval[1] > body_local->animation->interval[0])
        body->s.frame = body_local->animation->interval[1] - 1;
    client->body = body;
    player->svflags &= ~SVF_DEADMONSTER;
    Wow_SetStandMove(player);
    player->s.origin = graveyard;
    player->s.origin2 = (vec2_t){ graveyard.x, graveyard.y };
    return true;
}

bool Wow_ReclaimBody(edict_t *player) {
    wowClient_t *client;
    wowEntityLocal_t *local;
    wowEntityLocal_t *body_local;
    edict_t *body;
    vec2_t delta;
    uint32_t max_health;
    uint32_t max_mana;
    if (player == NULL || !player->inuse || player->client == NULL || player->s.number >= MAX_CLIENTS) return false;
    client = (wowClient_t *)player->client;
    local = Wow_EntityLocal(player);
    body = client->body;
    if (local == NULL || !local->dead || local->health != 0 || body == NULL) return false;
    if (body->s.number >= WOW_MAX_EDICTS || body != &wow_edicts[body->s.number] || !body->inuse) {
        client->body = NULL;
        return false;
    }
    body_local = Wow_EntityLocal(body);
    if (body_local == NULL || !body_local->dead || body_local->corpse_owner != player->s.number ||
        !(body->s.flags & EF_NOT_SELECTABLE)) {
        client->body = NULL;
        return false;
    }
    delta = Vector2_sub(&body->s.origin2, &player->s.origin2);
    if (delta.x * delta.x + delta.y * delta.y > WOW_SPIRIT_RECLAIM_RANGE * WOW_SPIRIT_RECLAIM_RANGE) return false;
    max_health = Wow_MaxHealth(player);
    max_mana = Wow_MaxMana(player);
    if (!max_health || !max_mana) return false;
    local->health = max_health / 2;
    local->mana = max_mana / 2;
    local->dead = false;
    local->death_time = 0;
    player->svflags &= ~SVF_DEADMONSTER;
    player->s.flags &= ~EF_NOT_SELECTABLE;
    Wow_SetStandMove(player);
    client->body = NULL;
    body->inuse = false;
    memset(body_local, 0, sizeof(*body_local));
    return true;
}
