#include "g_wow_local.h"

/* Stable sequence names must match for model registration and DBC requests. */
void G_M2AnimationName(uint16_t id, string_t out, uint32_t out_size) {
    cstring_t name = NULL;
    switch (id) {
        case  0: name = "Stand";          break;
        case  1: name = "Death";          break;
        case  2: name = "Spell";          break;
        case  3: name = "Stop";           break;
        case  4: name = "Walk";           break;
        case  5: name = "Run";            break;
        case  6: name = "Dead";           break;
        case  7: name = "Rise";           break;
        case  8: name = "StandWound";     break;
        case  9: name = "CombatWound";    break;
        case 10: name = "CombatCritical"; break;
        case 11: name = "ShuffleLeft";   break;
        case 12: name = "ShuffleRight";  break;
        case 13: name = "WalkBackwards"; break;
        case 14: name = "Stun";           break;
        case 15: name = "HandsClosed";    break;
        case 16: name = "AttackUnarmed";  break;
        case 17: name = "Attack1H";       break;
        case 18: name = "Attack2H";       break;
        case 19: name = "Attack2HL";      break;
        case 20: name = "ParryUnarmed";   break;
        case 21: name = "Parry1H";        break;
        case 22: name = "Parry2H";        break;
        case 23: name = "Parry2HL";       break;
        case 24: name = "ShieldBlock";    break;
        case 25: name = "ReadyUnarmed";   break;
        case 26: name = "Ready1H";        break;
        case 27: name = "Ready2H";        break;
        case 28: name = "Ready2HL";       break;
        case 29: name = "ReadyBow";       break;
        case 30: name = "Dodge";          break;
        case 37: name = "JumpStart";      break;
        case 38: name = "Jump";           break;
        case 39: name = "JumpEnd";        break;
        case 40: name = "Fall";           break;
        case 41: name = "SwimIdle";       break;
        case 42: name = "Swim";           break;
        case 46: name = "AttackBow";      break;
        case 49: name = "AttackRifle";    break;
        case 87: name = "AttackOff";      break;
        case 107: name = "AttackThrown";  break;
        case 53: name = "ReadySpellDirected"; break;
        case 54: name = "ReadySpellOmni";     break;
        case 55: name = "SpellCastDirected";  break;
        case 56: name = "SpellCastOmni";      break;
        default: break;
    }
    if (name) snprintf(out, out_size, "%s", name);
    else snprintf(out, out_size, "Animation%u", (unsigned)id);
}
