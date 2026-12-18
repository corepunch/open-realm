#include "s_skills.h"

#ifdef WC3_DEBUG_AUTOCAST
int G_AutocastDebugLevel(void) {
    cstring_t value;

    value = gi.CvarString("wc3_autocast_debug", "0");
    return value ? atoi(value) : 0;
}
#endif

cstring_t const raven_orders[] = { "ravenform", "unravenform", NULL };
cstring_t const ancient_root_orders[] = { "root", "unroot", NULL };
static cstring_t const mana_shield_orders[] = { "manashieldon", "manashieldoff", NULL };
static cstring_t const mana_flare_orders[] = { "manaflareon", "manaflareoff", NULL };
static cstring_t const replenish_life_orders[] = { "replenishlifeon", "replenishlifeoff", NULL };
static cstring_t const replenish_mana_orders[] = { "replenishmanaon", "replenishmanaoff", NULL };
static cstring_t const build_orders[] = { "build", NULL };
static cstring_t const hide_orders[] = { "ambush", NULL };
static cstring_t const grabtree_orders[] = { "grabtree", NULL };
static cstring_t const entangle_orders[] = {
    "entangle", "entangleinstant", "autoentangle", "autoentangleinstant", NULL
};

static ability_t abilitylist[] = {
    { STR_CmdStop, CAbilityStop, AB_COMMAND | AB_ENGINE_EVENTS | AB_QUEUEABLE },  // Stop command policy
    { STR_CmdMove, CAbilityMove, AB_COMMAND },  // Move — engine command
    { STR_CmdAttack, CAbilityAttack, AB_COMMAND },  // Attack — engine command
    { STR_CmdAttackGround, CAbilityAttackGround, AB_COMMAND },  // Attack Ground — artillery engine command
    { STR_CmdBuild, CAbilityBuild, AB_COMMAND, SPELL_TARGET_NONE, build_orders },  // Build — engine command and queued-order owner
    { STR_CmdHoldPos, CAbilityHoldPosition, AB_COMMAND | AB_ENGINE_EVENTS | AB_QUEUEABLE },  // Hold command policy
    { STR_CmdPatrol, CAbilityPatrol, AB_COMMAND },  // Patrol — engine command
    { STR_CmdRally, CAbilityRally, AB_COMMAND },  // Rally — engine command
    { STR_CmdCancel, CAbilityCancel, AB_COMMAND },  // Cancel — engine command
    { STR_CmdCancelBuild, CAbilityCancel, AB_COMMAND },  // Cancel Build — engine command
    { STR_CmdSelectSkill, CAbilitySelectSkill, AB_COMMAND },  // Select Skill — engine command
    { STR_CmdTrains, CAbilityTrain, 0 },  // Training — internal move identity

    { "Amrf", CAbilityRavenForm, AB_COMMAND | AB_UPDATE, SPELL_TARGET_NONE, raven_orders },  /* Medivh Crow Form */
    { "Arav", CAbilityRavenForm, AB_COMMAND | AB_UPDATE, SPELL_TARGET_NONE, raven_orders },  /* Storm Crow Form */

    /* BEGIN GENERATED ABILITY STRINGS */

    /* CampaignAbilityStrings.txt */
    { "Aamk", CAbilityAttributeModSkill, AB_SPELL },  /* Attribute Bonus */
    { "ACtn", CAbilitySpawnTentacle, AB_SPELL, SPELL_TARGET_POINT },  /* Spawn Tentacle */
    { "ACs7", CAbilitySpiritWolf, AB_SPELL },  /* Feral Spirit (Akama) */
    { "ANav", CAbilityAvatarCampaign, AB_SPELL },  /* Avatar */
    { "ANdc", CAbilityDarkConversion, AB_SPELL, SPELL_TARGET_UNIT },  /* Malganis - Dark Conversion */
    { "SNdc", CAbilityDarkConversion, AB_SPELL, SPELL_TARGET_UNIT },  /* Dark Conversion (Fast) */
    { "ANsh", CAbilityShockwaveCampaign, AB_SPELL, SPELL_TARGET_POINT },  /* Shockwave */
    { "ACs8", CAbilitySpiritBeast, AB_SPELL },  /* Spirit Beast */
    { "ANr2", CAbilityReincarnationCampaign, AB_SPELL },  /* Reincarnation */
    { "Afbb", CAbilityFeedbackCampaign, AB_SPELL | AB_TOGGLE },  /* Feedback (campaign toggle) */
    { "Andm", CAbilityAbolishMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Abolish Magic */
    { "Asb1", CAbilitySubmergeMyrmidon, AB_SPELL | AB_TOGGLE, SPELL_TARGET_NONE, submerge_orders },  /* Submerge */
    { "Asb2", CAbilitySubmergeRoyalGuard, AB_SPELL | AB_TOGGLE, SPELL_TARGET_NONE, submerge_orders },  /* Submerge */
    { "Asb3", CAbilitySubmergeSnapDragon, AB_SPELL | AB_TOGGLE, SPELL_TARGET_NONE, submerge_orders },  /* Submerge */
    { "ANha", CAbilityHarvest, AB_COMMAND },  /* Harvest */
    { "ANen", CAbilityEnsnare, AB_SPELL | AB_UPDATE, SPELL_TARGET_UNIT },  /* Ensnare */
    { "ACfu", CAbilityFrostArmor, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Frost Armor */
    { "ANpa", CAbilityParasiteCampaign, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Parasite */
    { "Acny", CAbilityCyclone, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Cyclone (naga; code=Acyc) */
    { "Ahnl", CAbilitySummoningRitual, AB_SPELL },  /* Summoning Ritual */
    { "ANcl", CAbilityChannel, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT_OR_POINT },  /* Channel: DataB picks the target */
    { "Arsq", CAbilitySummonQuilbeastCampaign, AB_SPELL },  /* Summon Quilbeast */
    { "Arsg", CAbilitySummonMisha, AB_SPELL },  /* Summon Misha */
    { "Arsp", CAbilityStampede, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Stampede */
    { "ANbr", CAbilityBattleRoar, AB_SPELL },  /* Battle Roar */
    { "ANsb", CAbilityStormBoltCampaign, AB_SPELL, SPELL_TARGET_UNIT },  /* Storm Bolt */
    { "ANcf", CAbilityBreathOfFireCampaign, AB_SPELL, SPELL_TARGET_POINT },  /* Breath of Fire */
    { "Acdh", CAbilityDrunkenHazeCampaign, AB_SPELL, SPELL_TARGET_UNIT },  /* Drunken Haze */
    { "Acef", CAbilityStormEarthFire, AB_SPELL },  /* "Storm, Earth, And Fire" */
    { "ANhw", CAbilityHealingWave, AB_SPELL, SPELL_TARGET_UNIT },  /* Healing Wave */
    { "ANhx", CAbilityHex, AB_SPELL, SPELL_TARGET_UNIT },  /* Hex */
    { "Arsw", CAbilitySerpentWard, AB_SPELL, SPELL_TARGET_POINT },  /* Serpent Ward */
    { "AOr2", CAbilityEnduranceAuraCampaign, AB_SPELL },  /* Endurance Aura */
    { "AOs2", CAbilityShockwaveCairne, AB_SPELL, SPELL_TARGET_POINT },  /* Shockwave */
    { "AOr3", CAbilityReincarnationCairne, AB_SPELL },  /* Reincarnation */
    { "AOw2", CAbilityWarStompCampaign, AB_SPELL },  /* War Stomp */
    { "AOls", CAbilityLocustSwarm, AB_SPELL },  /* Voodoo Spirits — shared swarm simulation, own data */

    /* CommonAbilityStrings.txt */
    { "Aall", CAbilityPassive, AB_PASSIVE },  /* Shop Sharing, Allied Bldg. */
    { "Abdt", CAbilityPassive, AB_PASSIVE },  /* Burrow Detection */
    { "Apit", CAbilityPurchaseItem, AB_COMMAND },  /* Shop Purchase Item */
    { "Ahar", CAbilityHarvest, AB_COMMAND },  /* Harvest */
    { "Ahrl", CAbilityHarvestLumber, AB_COMMAND },  /* Harvest */
    { "Arev", CAbilityPassive, AB_PASSIVE },  /* Revive Hero */
    { "Aawa", CAbilityPassive, AB_PASSIVE },  /* Revive Hero Instantly */
    { "Adet", CAbilityDetector, AB_PASSIVE },  /* Detector */
    { "Arep", CAbilityRepair, AB_COMMAND | AB_AUTOCAST },  /* Repair */
    { "AEpa", CAbilityPoisonArrows, AB_SPELL | AB_TOGGLE | AB_AUTOCAST },  /* Poison Arrows */
    { "AEbu", CAbilityBuild, AB_COMMAND },  /* Build (Night Elf) */
    { "AGbu", CAbilityBuild, AB_COMMAND },  /* Build (Naga) */
    { "AHbu", CAbilityBuild, AB_COMMAND },  /* Build (Human) */
    { "AHer", CAbilityPassive, AB_PASSIVE },  /* Hero */
    { "ANbu", CAbilityBuild, AB_COMMAND },  /* Build (Neutral) */
    { "AObu", CAbilityBuild, AB_COMMAND },  /* Build (Orc) */
    { "ARal", CAbilityRally, AB_COMMAND },  /* Rally */
    { "AUbu", CAbilityBuild, AB_COMMAND },  /* Build (Undead) */
    { "Aalr", CAbilityPassive, AB_PASSIVE },  /* Alarm */
    { "Aatk", CAbilityAttack, AB_COMMAND },  /* Attack */
    { "Afih", CAbilityOnFireHuman, AB_PASSIVE },  /* On Fire (Human) */
    { "Afin", CAbilityOnFireHuman, AB_PASSIVE },  /* On Fire (Night Elf) */
    { "Afio", CAbilityOnFireHuman, AB_PASSIVE },  /* On Fire (Orc) */
    { "Afir", CAbilityOnFireHuman, AB_PASSIVE },  /* On Fire */
    { "Afiu", CAbilityOnFireHuman, AB_PASSIVE },  /* On Fire (Undead) */
    { "Aloc", CAbilityPassive, AB_PASSIVE },  /* Locust */
    { "Amov", CAbilityMove, AB_COMMAND },  /* Move */
    { "Atdp", CAbilityCargoDrop, AB_COMMAND },  /* Drop Pilot */
    { "Atlp", CAbilityCargoLoad, AB_COMMAND },  /* Load Pilot */
    { "Attu", CAbilityPassive, AB_PASSIVE },  /* Turret */

    /* HumanAbilityStrings.txt */
    { "Amls", CAbilityMagicLeash, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT },  /* Aerial Shackles */
    { "Afbk", CAbilityFeedback, AB_PASSIVE },  /* Feedback */
    { "Acmg", CAbilityControlMagic, AB_SPELL, SPELL_TARGET_UNIT },  /* Control Magic */
    { "AHdr", CAbilityDrain, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT },  /* Siphon Mana */
    { "Aflk", CAbilityPassive, AB_PASSIVE },  /* Flak Cannons */
    { "Afsh", CAbilityPassive, AB_PASSIVE },  /* Fragmentation Shards */
    { "Aroc", CAbilityPassive, AB_PASSIVE },  /* Barrage */
    { "Amdf", CAbilityMagicDefense, AB_SPELL | AB_TOGGLE },  /* Magic Defense */
    { "Asph", CAbilityPassive, AB_PASSIVE },  /* Sphere */
    { "Asps", CAbilitySpellSteal, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Spell Steal */
    { "Aclf", CAbilityCloudOfFog, AB_SPELL, SPELL_TARGET_POINT },  /* Cloud */
    { "AHfs", CAbilityFlameStrike, AB_SPELL, SPELL_TARGET_POINT },  /* Flame Strike */
    { "AHbn", CAbilityBanish, AB_SPELL, SPELL_TARGET_UNIT },  /* Banish */
    { "AHpx", CAbilitySummonPhoenix, AB_SPELL },  /* Phoenix */
    { "Aphx", CAbilityPhoenixMorphing, AB_PASSIVE | AB_UPDATE },  /* Phoenix Morphing (Egg Related) */
    { "Apxf", CAbilityPhoenixFire, AB_PASSIVE | AB_UPDATE },  /* Phoenix Fire */
    { "Agyb", CAbilityPassive, AB_PASSIVE },  /* Flying Machine Bombs */
    { "Asth", CAbilityPassive, AB_PASSIVE },  /* Storm Hammers */
    { "Agyv", CAbilityTrueSight, AB_PASSIVE },  /* True Sight */
    { "Adef", CAbilityDefend, AB_SPELL | AB_TOGGLE },  /* Defend */
    { "Afla", CAbilityFlare, AB_SPELL, SPELL_TARGET_POINT },  /* Flare */
    { "Adts", CAbilityMagicSentry, AB_PASSIVE },  /* Magic Sentry */
    { "Ainf", CAbilityInnerFire, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Inner Fire */
    { "Adis", CAbilityDispelMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Dispel Magic */
    { "Ahea", CAbilityHeal, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Heal */
    { "Aslo", CAbilitySlow, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Slow */
    { "Aivs", CAbilityInvisibility, AB_SPELL, SPELL_TARGET_UNIT },  /* Invisibility */
    { "Aply", CAbilityPolymorph, AB_SPELL, SPELL_TARGET_UNIT },  /* Polymorph */
    { "ACpy", CAbilityPolymorph, AB_SPELL, SPELL_TARGET_UNIT },  /* Polymorph (creep) */
    { "AHbz", CAbilityBlizzard, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Blizzard */
    { "AHwe", CAbilityWaterElemental, AB_SPELL },  /* Summon Water Elemental */
    { "AHab", CAbilityPassive, AB_PASSIVE },  /* Brilliance Aura */
    { "AHmt", CAbilityMassTeleport, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT },  /* Mass Teleport */
    { "AHtb", CAbilityThunderBolt, AB_SPELL, SPELL_TARGET_UNIT },  /* Storm Bolt */
    { "AHtc", CAbilityThunderClap, AB_SPELL },  /* Thunder Clap */
    { "AHbh", CAbilityPassive, AB_PASSIVE },  /* Bash */
    { "AHav", CAbilityAvatar, AB_SPELL },  /* Avatar */
    { "AHhb", CAbilityHolyBolt, AB_SPELL, SPELL_TARGET_UNIT },  /* Holy Light */
    { "AHds", CAbilityDivineShield, AB_SPELL },  /* Divine Shield */
    { "AHad", CAbilityAuraDevotion, AB_PASSIVE },  /* Devotion Aura */
    { "AHre", CAbilityResurrection, AB_SPELL, SPELL_TARGET_NONE },  /* Resurrection */
    { "Amil", CAbilityMilitia, AB_COMMAND },  /* Call to Arms */
    { "Amic", CAbilityMilitiaConvert, AB_COMMAND | AB_SEPARATE_OFF },  /* Call To Arms */

    /* ItemAbilityStrings.txt */
    { "AIsm", CAbilityStrengthMod, AB_ITEM | AB_POWERUP },  /* Item Strength Gain */
    { "AIam", CAbilityStrengthMod, AB_ITEM | AB_POWERUP },  /* Item Agility Gain */
    { "AIat", CAbilityAttackBonus, 0 },  /* Item Damage Bonus */
    { "AIt6", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +6 */
    { "AIt9", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +9 */
    { "AItc", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +12 */
    { "AItf", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +15 */
    { "AItg", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +1 */
    { "AIth", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +2 */
    { "AIti", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +4 */
    { "AItj", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +5 */
    { "AItk", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +7 */
    { "AItl", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +8 */
    { "AItn", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +10 */
    { "AItx", CAbilityAttackBonus, 0 },  /* Item Damage Bonus +20 */
    { "AIde", CAbilityDefenseBonus, 0 },  /* Item Armor Bonus */
    { "AIem", CAbilityExperienceMod, AB_ITEM | AB_POWERUP },  /* Item Experience Gain */
    { "AIlm", CAbilityLevelMod, AB_ITEM | AB_POWERUP },  /* Item Level Gain */
    { "AIim", CAbilityStrengthMod, AB_ITEM | AB_POWERUP },  /* Item Intelligence Gain */
    { "AIxm", CAbilityStrengthMod, AB_ITEM | AB_POWERUP },  /* Item Int/Agi/Str gain */
    { "AIhe", CAbilityItemHeal, AB_ITEM },  /* Item Healing */
    { "AIvi", CAbilityItemInvis, AB_ITEM },  /* Item Temporary Invisibility */
    { "AIma", CAbilityItemManaRestore, AB_ITEM },  /* Item Mana Regain */
    { "AIrl", CAbilityItemRegeneration, AB_SPELL | AB_STATUS_EVENTS | AB_ENGINE_EVENTS, SPELL_TARGET_UNIT }, /* Healing Salve */
    { "AIre", CAbilityItemRestore, AB_ITEM },  /* Potion of Restoration */
    { "AIsl", CAbilityItemRegeneration, AB_ITEM | AB_STATUS_EVENTS | AB_ENGINE_EVENTS }, /* Scroll of Regeneration */
    { "AIpl", CAbilityItemRegeneration, AB_ITEM | AB_STATUS_EVENTS | AB_ENGINE_EVENTS }, /* Lesser Clarity Potion */
    { "AIpr", CAbilityItemRegeneration, AB_ITEM | AB_STATUS_EVENTS | AB_ENGINE_EVENTS }, /* Clarity Potion */
    { "AIp1", CAbilityItemRegeneration, AB_ITEM | AB_STATUS_EVENTS | AB_ENGINE_EVENTS }, /* Minor Replenishment Potion */
    { "AIp2", CAbilityItemRegeneration, AB_ITEM | AB_STATUS_EVENTS | AB_ENGINE_EVENTS }, /* Lesser Replenishment Potion */
    { "AIp3", CAbilityItemRegeneration, AB_ITEM | AB_STATUS_EVENTS | AB_ENGINE_EVENTS }, /* Replenishment Potion */
    { "AIp4", CAbilityItemRegeneration, AB_ITEM | AB_STATUS_EVENTS | AB_ENGINE_EVENTS }, /* Greater Replenishment Potion */
    { "AIp5", CAbilityItemRegeneration, AB_ITEM | AB_STATUS_EVENTS | AB_ENGINE_EVENTS }, /* Lesser Scroll of Replenishment */
    { "AIp6", CAbilityItemRegeneration, AB_ITEM | AB_STATUS_EVENTS | AB_ENGINE_EVENTS }, /* Greater Scroll of Replenishment */
    { "AIda", CAbilityItemDefenseAoe, AB_ITEM },  /* Item Temporary Area Armor Bonus */
    { "AIco", CAbilityCharm, AB_SPELL, SPELL_TARGET_UNIT },  /* Item Command */
    { "AIfs", CAbilityFigurineSkeleton, AB_ITEM },  /* Item Figurine Summon */
    { "AImi", CAbilityMaxLifeMod, AB_ITEM | AB_POWERUP },  /* Item Permanent Life Gain */
    { "AIab", CAbilityAttributeBonus, 0 },  /* Item Hero Stat Bonus */
    { "AIml", CAbilityMaxLifeBonus, 0 },  /* Item Life Bonus */
    { "Arel", CAbilityLifeRegenBonus, 0 },  /* Item Life Regeneration */
    { "AImm", CAbilityMaxManaBonus, 0 },  /* Item Mana Bonus */
    { "AIct", CAbilityItemChangeTOD, AB_ITEM },  /* Change Time of Day */

    /* NeutralAbilityStrings.txt */
    { "ANab", CAbilityAcidBomb, AB_SPELL, SPELL_TARGET_UNIT },  /* Acid Bomb */
    { "ANms", CAbilityManaShield, AB_SPELL | AB_TOGGLE, SPELL_TARGET_NONE, mana_shield_orders },  /* Mana Shield */
    { "ACmf", CAbilityManaShield, AB_SPELL | AB_TOGGLE, SPELL_TARGET_NONE, mana_shield_orders },  /* Mana Shield (creep) */
    { "ANrf", CAbilityRainOfFire, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Rain of Fire */
    { "AHca", CAbilityColdArrows, AB_SPELL | AB_TOGGLE | AB_AUTOCAST },  /* Cold Arrows */
    { "ANht", CAbilityHowlOfTerror, AB_SPELL },  /* Howl of Terror */
    { "ANca", CAbilityCleavingAttack, AB_PASSIVE },  /* Cleaving Attack */
    { "ANdo", CAbilityDoom, AB_SPELL, SPELL_TARGET_UNIT },  /* Doom */
    { "ANdr", CAbilityDrainNeutral, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT },  /* Life Drain */
    { "ANbf", CAbilityBreathOfFire, AB_SPELL, SPELL_TARGET_POINT },  /* Breath of Fire */
    { "ANsg", CAbilitySummonGrizzly, AB_SPELL },  /* Summon Bear */
    { "ANsq", CAbilitySummonQuillbeast, AB_SPELL },  /* Summon Quilbeast */
    { "ANsw", CAbilitySummonWarEagle, AB_SPELL },  /* Summon Hawk */
    { "ANst", CAbilityStampede, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Stampede */
    { "ANfs", CAbilityFlameStrikeNeutral, AB_SPELL, SPELL_TARGET_POINT },  /* Flame Strike */
    { "AInv", CAbilityInventory, AB_PASSIVE },  /* Inventory */
    { "ANdb", CAbilityDrunkenBrawler, AB_PASSIVE },  /* Drunken Brawler */
    { "ANdh", CAbilityDrunkenHaze, AB_SPELL, SPELL_TARGET_UNIT },  /* Drunken Haze */
    { "ANsi", CAbilitySilence, AB_SPELL, SPELL_TARGET_POINT },  /* Silence */
    { "ANba", CAbilityBlackArrow, AB_SPELL | AB_TOGGLE | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Black Arrow */
    { "ANch", CAbilityCharm, AB_SPELL, SPELL_TARGET_UNIT },  /* Charm */
    { "ANto", CAbilityTornado, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Tornado */
    { "Abgm", CAbilityBlightedGoldMine, 0 },  /* Blighted Gold Mine Ability */
    { "Aegm", CAbilityEntangledGoldMine, AB_PASSIVE | AB_UPDATE },  /* Entangled Gold Mine Ability */
    { "Aloa", CAbilityCargoLoad, AB_COMMAND },  /* Load */
    { "Adro", CAbilityCargoDrop, AB_COMMAND },  /* Unload */
    { "Adri", CAbilityCargoDropInstant, AB_COMMAND },  /* Unload Instant */
    { "Abun", CAbilityPassive, AB_PASSIVE },  /* Cargo Hold (Orc Burrow) */
    { "Acar", CAbilityPassive, AB_PASSIVE },  /* Cargo Hold */
    { "Aneu", CAbilityPassive, AB_PASSIVE },  /* Select Hero */
    { "Ane2", CAbilityPassive, AB_PASSIVE },  /* Neutral Building (any unit) */
    { "ANfb", CAbilityFireBolt, AB_SPELL, SPELL_TARGET_UNIT },  /* Firebolt */
    { "Agld", CAbilityGoldMine, 0 },  /* Gold Mine ability */
    { "Artn", CAbilityReturn, AB_COMMAND },  /* Return */
    { "Avul", CAbilityPassive, AB_PASSIVE },  /* Invulnerable */
    { "Abli", CAbilityBlightGrowth, AB_PASSIVE | AB_UPDATE | AB_INNATE },  /* Blight */
    { "ANfl", CAbilityForkedLightning, AB_SPELL, SPELL_TARGET_UNIT },  /* Forked Lightning */

    /* NightElfAbilityStrings.txt */
    { "AEbl", CAbilityBlink, AB_SPELL, SPELL_TARGET_POINT },  /* Blink */
    { "AEfk", CAbilityFanOfKnives, AB_SPELL },  /* Fan of Knives */
    { "AEsh", CAbilityShadowStrike, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Shadow Strike */
    { "AEsv", CAbilitySpiritOfVengeance, AB_SPELL },  /* Vengeance */
    { "Aeat", CAbilityEatTree, AB_SPELL, SPELL_TARGET_UNIT },  /* Eat Tree */
    { "Ambt", CAbilityManaBattery, AB_SPELL | AB_AUTOCAST | AB_UPDATE, SPELL_TARGET_UNIT },  /* Replenish Mana and Life */
    { "Awha", CAbilityWispHarvest, AB_COMMAND },  /* Gather */
    { "Aent", CAbilityEntangle, AB_COMMAND, SPELL_TARGET_NONE, entangle_orders },  /* Entangle Gold Mine */
    { "Aenc", CAbilityPassive, AB_PASSIVE },  /* Load */
    { "Aroo", CAbilityRoot, AB_COMMAND | AB_UPDATE, SPELL_TARGET_NONE, ancient_root_orders },  /* Root */
    { "AEmb", CAbilityManaBurn, AB_SPELL, SPELL_TARGET_UNIT },  /* Mana Burn */
    { "AEim", CAbilityImmolation, AB_SPELL | AB_TOGGLE | AB_UPDATE },  /* Immolation */
    { "AEev", CAbilityPassive, AB_PASSIVE },  /* Evasion */
    { "AEme", CAbilityMetamorphosis, AB_SPELL },  /* Metamorphosis */
    { "AEer", CAbilityEntanglingRoots, AB_SPELL, SPELL_TARGET_UNIT },  /* Entangling Roots */
    { "Aenr", CAbilityEntanglingRoots, AB_SPELL, SPELL_TARGET_UNIT },  /* Entangling Roots (creep) */
    { "Aenw", CAbilityEntanglingRoots, AB_SPELL, SPELL_TARGET_UNIT },  /* Entangling Seaweed */
    { "AEfn", CAbilityForceOfNature, AB_SPELL, SPELL_TARGET_POINT },  /* Force of Nature */
    { "AEah", CAbilityCreepAura, AB_PASSIVE },  /* Thorns Aura */
    { "AEtq", CAbilityTranquility, AB_SPELL | AB_CHANNEL },  /* Tranquility */
    { "AHfa", CAbilityFlamingArrows, AB_SPELL | AB_TOGGLE | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Searing Arrows */
    { "ACsa", CAbilityFlamingArrows, AB_SPELL | AB_TOGGLE | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Searing Arrows (creep) */
    { "AEar", CAbilityCreepAura, AB_PASSIVE },  /* Trueshot Aura */
    { "AEsf", CAbilityStarfall, AB_SPELL | AB_CHANNEL },  /* Starfall */
    { "Aren", CAbilityRepairGeneric, AB_COMMAND | AB_AUTOCAST },  /* Renew */
    { "Afae", CAbilityFaerieFire, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Faerie Fire */
    { "Arej", CAbilityRejuvination, AB_SPELL, SPELL_TARGET_UNIT },  /* Rejuvenation */
    { "Aroa", CAbilityRoar, AB_SPELL },  /* Roar */

    /* OrcAbilityStrings.txt */
    { "AOhw", CAbilityHealingWave, AB_SPELL, SPELL_TARGET_UNIT },  /* Healing Wave */
    { "AOhx", CAbilityHex, AB_SPELL, SPELL_TARGET_UNIT },  /* Hex */
    { "AOvd", CAbilityVoodoo, AB_SPELL },  /* Big Bad Voodoo */
    { "Astd", CAbilityStandDown, AB_COMMAND },  /* Stand Down */
    { "Abtl", CAbilityBattlestations, AB_COMMAND },  /* Battle Stations */
    { "AOwk", CAbilityWindWalk, AB_SPELL | AB_COOLDOWN_ON_STATUS_REMOVE | AB_STATUS_EVENTS },  /* Wind Walk */
    { "AOmi", CAbilityMirrorImage, AB_SPELL },  /* Mirror Image */
    { "AOcr", CAbilityCreepAura, AB_PASSIVE },  /* Critical Strike */
    { "AOww", CAbilityWhirlwind, AB_SPELL | AB_CHANNEL },  /* Bladestorm */
    { "AOcl", CAbilityChainLightning, AB_SPELL, SPELL_TARGET_UNIT },  /* Chain Lightning */
    { "AOfs", CAbilityFarSight, AB_SPELL, SPELL_TARGET_POINT },  /* Far Sight */
    { "AOsf", CAbilitySpiritWolf, AB_SPELL },  /* Feral Spirit */
    { "AOeq", CAbilityEarthquake, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Earthquake */
    { "AOsh", CAbilityShockwave, AB_SPELL, SPELL_TARGET_POINT },  /* Shockwave */
    { "AOae", CAbilityPassive, AB_PASSIVE },  /* Endurance Aura */
    { "AOre", CAbilityReincarnation, AB_PASSIVE },  /* Reincarnation */
    { "AOws", CAbilityStomp, AB_SPELL },  /* War Stomp */
    { "Ablo", CAbilityBloodlust, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Bloodlust */

    /* UndeadAbilityStrings.txt */
    { "AUim", CAbilityImpale, AB_SPELL, SPELL_TARGET_POINT },  /* Impale */
    { "AUts", CAbilityPassive, AB_PASSIVE },  /* Spiked Carapace */
    { "AUcb", CAbilityCarrionScarabs, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Carrion Beetles */
    { "AUls", CAbilityLocustSwarm, AB_SPELL },  /* Locust Swarm continues while its caster acts */
    { "Aaha", CAbilityAcolyteHarvest, AB_COMMAND },  /* Gather */
    { "AUdc", CAbilityDeathCoil, AB_SPELL, SPELL_TARGET_UNIT },  /* Death Coil */
    { "AUau", CAbilityCreepAura, AB_PASSIVE },  /* Unholy Aura */
    { "AUdp", CAbilityDeathPact, AB_SPELL, SPELL_TARGET_UNIT },  /* Death Pact */
    { "AUan", CAbilityAnimateDead, AB_SPELL },  /* Animate Dead */
    { "AUa2", CAbilityAnimateDead, AB_SPELL },  /* Animate Dead (2.0.3 ability-preserving variant) */
    { "AUcs", CAbilityCarrionSwarm, AB_SPELL, SPELL_TARGET_POINT },  /* Carrion Swarm */
    { "ACca", CAbilityCarrionSwarm, AB_SPELL, SPELL_TARGET_POINT },  /* Carrion Swarm (creep) */
    { "ACcv", CAbilityCarrionSwarm, AB_SPELL, SPELL_TARGET_POINT },  /* Crushing Wave */
    { "ACc2", CAbilityCarrionSwarm, AB_SPELL, SPELL_TARGET_POINT },  /* Crushing Wave (Dragon Turtle) */
    { "ACc3", CAbilityCarrionSwarm, AB_SPELL, SPELL_TARGET_POINT },  /* Crushing Wave (Lesser) */
    { "AUsl", CAbilitySleep, AB_SPELL, SPELL_TARGET_UNIT },  /* Sleep */
    { "ACsl", CAbilitySleep, AB_SPELL, SPELL_TARGET_UNIT },  /* Sleep (creep) */
    { "AUav", CAbilityCreepAura, AB_PASSIVE },  /* Vampiric Aura */
    { "AUfn", CAbilityFrostNova, AB_SPELL, SPELL_TARGET_UNIT },  /* Frost Nova */
    { "AUfa", CAbilityFrostArmor, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Frost Armor */
    { "AUfu", CAbilityFrostArmor, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Frost Armor */
    { "AUdr", CAbilityDarkRitual, AB_SPELL, SPELL_TARGET_UNIT },  /* Dark Ritual */
    { "AUdd", CAbilityDeathAndDecay, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Death And Decay */
    { "Arst", CAbilityRepairGeneric, AB_COMMAND | AB_AUTOCAST },  /* Restore */
    { "AUin", CAbilityDreadLordInferno, AB_SPELL, SPELL_TARGET_POINT },  /* Inferno */

    /* No AbilityStrings source file */
    { "Acoi", CAbilityCoupleInstant, AB_COMMAND },  /* Couple Instant */

    /* Concrete AbilityData entries without a generated AbilityStrings entry. */
    { "AAns", CAbilityPassive, AB_PASSIVE },  /* AAns */
    { "Atpi", CAbilityPassive, AB_PASSIVE },  /* Atpi */
    /* END GENERATED ABILITY STRINGS */
    /* BEGIN GENERATED TODO ABILITIES */

    /* CampaignAbilityStrings.txt */

    /* ItemAbilityStrings.txt */
    { "AIsp", CAbilityItemSpeed, AB_ITEM | AB_POWERUP },  /* Item Temporary Speed Bonus */
    // TODO: AIdm a_bounce  /* Item Area tree/wall damage */
    // TODO: AIfl a_button  /* Item Capture The Flag */
    // TODO: AIfm a_button  /* Item Capture The Flag */
    // TODO: AIfn a_button  /* Item Capture The Flag */
    // TODO: AIfo a_button  /* Item Capture The Flag */
    // TODO: AIfe a_button  /* Item Capture The Flag */
    { "AIha", CAbilityItemHealAoe, AB_ITEM | AB_POWERUP },  /* Item Area Healing / Healing Runes */
    { "AIvu", CAbilityItemInvul, AB_ITEM },  /* Item Temporary Invulnerability */
    { "AImr", CAbilityItemManaAoe, AB_ITEM | AB_POWERUP }, /* Item Area Mana Regain */
    { "APmr", CAbilityItemManaAoe, AB_ITEM | AB_POWERUP }, /* Rune of Mana */
    { "APmg", CAbilityItemManaAoe, AB_ITEM | AB_POWERUP }, /* Rune of Greater Mana */
    // TODO: AIre a_item_restore  /* Item Heal/Mana Regain */
    { "AIra", CAbilityItemRestoreAoe, AB_ITEM | AB_POWERUP }, /* Item Area Heal/Mana Regain */
    { "AIta", CAbilityItemDetectAoe, AB_SPELL, SPELL_TARGET_POINT },  /* Crystal Ball */
    // TODO: AIrm a_item_regen_mana  /* Item Mana Regeneration */
    // TODO: AIil a_item_illusion  /* Item Illusions */
    { "AIdi", CAbilityItemDispelAoe, AB_ITEM | AB_POWERUP },  /* Item Area Dispel / Rune of Dispel Magic */
    { "AIfb", CAbilityAttackBonus, 0 },  /* Item Attack Fire Bonus (orb) */
    { "AIlb", CAbilityAttackBonus, 0 },  /* Item Attack Lightning Bonus (orb) */
    { "AIll", CAbilityAttackBonus, 0 },  /* Orb of Lightning attack bonus; hit proc is handled by S_OrbOnHit */
    { "AIsb", CAbilityAttackBonus, 0 },  /* Orb of Slow attack bonus; slow proc is handled by S_OrbOnHit */
    { "AIob", CAbilityAttackBonus, 0 },  /* Item Attack Frost Bonus (orb) */
    { "AIlp", CAbilityPurge, AB_SPELL, SPELL_TARGET_UNIT },  /* Item Purge */
    { "AIpb", CAbilityAttackBonus, 0 },  /* Item Attack Poison Bonus (orb) */
    { "AIcb", CAbilityAttackBonus, 0 },  /* Item Attack Corruption Bonus (orb) */
    // TODO: AIsi a_sight_bonus  /* Item Sight Range Bonus */
    { "AIso", CAbilitySoulTrap, AB_SPELL, SPELL_TARGET_UNIT },  /* Item Soul Theft */
    { "Asou", CAbilitySoulTrapped, AB_PASSIVE },  /* Item Soul Possession */
    // TODO: AIrc a_item_reincarnation  /* Item Reincarnation */
    // TODO: AIrt a_item_recall  /* Item Recall */
    { "AItp", CAbilityMassTeleport, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT },  /* Scroll of Town Portal */
    { "AIpm", CAbilityPlaceMine, AB_SPELL, SPELL_TARGET_POINT },  /* Item Place Goblin Land Mine */
    // TODO: AIaa a_damage_bonus_base  /* Item Permanent Damage Gain */
    // TODO: AIva a_attack_mod  /* Item Life Steal */
    { "AIad", CAbilityAuraDevotion, AB_PASSIVE },  /* Lion Horn item aura (code=aura) */
    { "AIcf", CAbilityItemImmolation, AB_PASSIVE | AB_UPDATE },  /* Held-item Immolation */
    { "AIzb", CAbilityAttackBonus, 0 },  /* Item Freeze Damage Bonus (orb) */
    // TODO: Arel a_aura_regen_life  /* Item Life Regeneration */
    { "Aami", CAbilityAntiMagicShellInstant, AB_SPELL, SPELL_TARGET_UNIT },  /* Item Anti-Magic Shell Instant */
    // TODO: AIas a_unknown  /* Item Attack Speed Bonus */
    // TODO: AIan a_simple_spell  /* Item Animate Dead */
    { "AIrs", CAbilityItemResurrection, AB_ITEM }, /* Scroll of Resurrection */
    { "APrl", CAbilityItemResurrection, AB_ITEM | AB_POWERUP },  /* Rune of Lesser Resurrection */
    { "APrr", CAbilityItemResurrection, AB_ITEM | AB_POWERUP },  /* Rune of Greater Resurrection */
    // TODO: AIms a_move_speed_bonus  /* Item Move Speed Bonus */
    { "AIgo", CAbilityItemGold, AB_ITEM | AB_POWERUP },  /* Chest of Gold / Gold Coins */
    { "AIlu", CAbilityItemLumber, AB_ITEM | AB_POWERUP },  /* Bundle of Lumber */
    { "AIfa", CAbilityFlare, AB_SPELL, SPELL_TARGET_POINT },  /* Flare Gun */
    { "AIrv", CAbilityItemRevealEntireMap, AB_ITEM | AB_POWERUP }, /* Glyph of Omniscience */
    { "AIwb", CAbilityWeb, AB_SPELL | AB_UPDATE, SPELL_TARGET_UNIT },  /* Spider Silk / Item Web */
    { "AImo", CAbilityMonsterLure, AB_SPELL, SPELL_TARGET_POINT },  /* Monster Lure */
    { "AIdc", CAbilityItemChainDispel, AB_SPELL, SPELL_TARGET_UNIT },  /* Wand of Neutralization */
    // TODO: AIri a_item_speed  /* Random Item */
    { "Ablp", CAbilityItemBlight, AB_SPELL, SPELL_TARGET_POINT }, /* Sacrificial Skull / Blight Placement */
    // TODO: Aste a_figurine_rock_golem  /* Steal */
    // TODO: AIpv a_item_mana_restore_aoe  /* Vampiric Potion */
    { "AIsr", CAbilityPassive, 0 },  /* Item Spell Damage Reduction */
    { "AIbl", CAbilityTinyStructure, AB_SPELL, SPELL_TARGET_POINT }, /* Build Tiny Castle */
    { "AIbg", CAbilityTinyStructure, AB_SPELL, SPELL_TARGET_POINT }, /* Build Tiny Great Hall */
    { "AIbt", CAbilityTinyStructure, AB_SPELL, SPELL_TARGET_POINT }, /* Build Tiny Scout Tower */
    { "AIbb", CAbilityTinyStructure, AB_SPELL, SPELL_TARGET_POINT }, /* Build Tiny Blacksmith */
    { "AIbf", CAbilityTinyStructure, AB_SPELL, SPELL_TARGET_POINT }, /* Build Tiny Farm */
    { "AIbr", CAbilityTinyStructure, AB_SPELL, SPELL_TARGET_POINT }, /* Build Tiny Lumber Mill */
    { "AIbs", CAbilityTinyStructure, AB_SPELL, SPELL_TARGET_POINT }, /* Build Tiny Barracks */
    { "AIbh", CAbilityTinyStructure, AB_SPELL, SPELL_TARGET_POINT }, /* Build Tiny Altar of Kings */
    { "Ashs", CAbilityShadowSight, AB_SPELL, SPELL_TARGET_UNIT },  /* Wand of Shadowsight */
    { "Aret", CAbilityItemRetraining, AB_ITEM },  /* Tome of Retraining */
    { "ANpr", CAbilityItemPreservation, AB_SPELL, SPELL_TARGET_UNIT },  /* Staff of Preservation */
    { "Amec", CAbilityMechanicalCritter, AB_ITEM },  /* Mechanical Critter */
    // TODO: ANss a_bounce  /* Spell Shield */
    { "ANse", CAbilitySpellShieldAoe, AB_ITEM | AB_POWERUP }, /* Rune of Shielding */
    // TODO: Aspb a_bounce  /* Spell Book */
    { "AIrd", CAbilityRaiseDead, AB_SPELL },  /* Raise Dead (Item) */
    { "ANsa", CAbilityItemSanctuary, AB_SPELL | AB_STATUS_EVENTS | AB_UPDATE, SPELL_TARGET_UNIT },  /* Staff of Sanctuary */
    { "APsa", CAbilityItemSpeedAoe, AB_ITEM | AB_POWERUP },  /* Rune of Speed */
    { "AIsa", CAbilityItemSpeedAoe, AB_ITEM | AB_POWERUP },  /* Scroll of Haste / Speed AOE */
    { "AItb", CAbilityItemDetectByBuff, AB_ITEM },  /* Dust of Appearance */
    // TODO: AIsb CAbilityItemHeal  /* Orb of Slow */
    // TODO: ANbs a_spell  /* Orb of Darkness */
    { "AIrb", CAbilityItemRebirth, AB_ITEM | AB_POWERUP }, /* Rune of Rebirth */
    { "AUds", CAbilityDarkSummoning, AB_SPELL, SPELL_TARGET_POINT },  /* Diamond of Summoning */
    // TODO: AIdd CAbilityItemHeal  /* Defend */
    // TODO: AIsh a_item_town_portal  /* Summon Headhunter */

    /* NeutralAbilityStrings.txt */
    { "ANic", CAbilityIncinerate, AB_PASSIVE },  /* Incinerate */
    { "ANia", CAbilityIncinerate, AB_SPELL | AB_TOGGLE | AB_AUTOCAST },  /* Incinerate Arrow */
    { "ANso", CAbilitySoulBurn, AB_SPELL, SPELL_TARGET_UNIT },  /* Soul Burn */
    { "ANlm", CAbilityWaterElemental, AB_SPELL },  /* Summon Lava Spawn */
    { "ANvc", CAbilityVolcano, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Volcano */
    { "ANsy", CAbilityPocketFactory, AB_SPELL, SPELL_TARGET_POINT },  /* Pocket Factory */
    { "ANs1", CAbilityPocketFactory, AB_SPELL, SPELL_TARGET_POINT },  /* Pocket Factory (Level 1) */
    { "ANs2", CAbilityPocketFactory, AB_SPELL, SPELL_TARGET_POINT },  /* Pocket Factory (Level 2) */
    { "ANs3", CAbilityPocketFactory, AB_SPELL, SPELL_TARGET_POINT },  /* Pocket Factory (Level 3) */
    { "ANcs", CAbilityClusterRockets, AB_SPELL, SPELL_TARGET_POINT },  /* Cluster Rockets */
    { "ANc1", CAbilityClusterRockets, AB_SPELL, SPELL_TARGET_POINT },
    { "ANc2", CAbilityClusterRockets, AB_SPELL, SPELL_TARGET_POINT },
    { "ANc3", CAbilityClusterRockets, AB_SPELL, SPELL_TARGET_POINT },
    { "ANeg", CAbilityEngineeringUpgrade, AB_PASSIVE },  /* Engineering Upgrade */
    { "ANrg", CAbilityRoboGoblin, AB_SPELL },  /* Robo-Goblin */
    { "ANg1", CAbilityRoboGoblin, AB_SPELL },
    { "ANg2", CAbilityRoboGoblin, AB_SPELL },
    { "ANg3", CAbilityRoboGoblin, AB_SPELL },
    { "ANde", CAbilityDemolish, AB_PASSIVE },  /* Demolish */
    { "ANd1", CAbilityDemolish, AB_PASSIVE },
    { "ANd2", CAbilityDemolish, AB_PASSIVE },
    { "ANd3", CAbilityDemolish, AB_PASSIVE },
    { "ANfy", CAbilityFactory, AB_PASSIVE },  /* Factory */
    { "ANhs", CAbilityHealingSpray, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Healing Spray */
    { "ANcr", CAbilityMetamorphosis, AB_SPELL },  /* Chemical Rage */
    { "ANtm", CAbilityTransmute, AB_SPELL, SPELL_TARGET_UNIT },  /* Transmute */
    { "Aasl", CAbilitySlowAura, AB_PASSIVE },  /* Slow Aura */
    { "Atdg", CAbilityTornadoDamage, AB_PASSIVE },  /* Building Damage Aura */
    { "Atsp", CAbilityTornadoSpin, AB_PASSIVE },  /* Tornado Spin */
    { "Atwa", CAbilityWander, AB_PASSIVE },  /* Tornado Wander: autonomous movement */
    { "ANef", CAbilityStormEarthFire, AB_SPELL },  /* Storm, Earth, And Fire */
    { "ACbf", CAbilityFrostNova, AB_SPELL, SPELL_TARGET_UNIT },  /* Breath of Frost */
    { "ANmr", CAbilityMindRot, AB_PASSIVE },  /* Mind Rot */
    { "ANmo", CAbilityMonsoon, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Monsoon */
    { "ANwm", CAbilityWaterElemental, AB_SPELL },  /* Watery Minion */
    { "Arng", CAbilityRevenge, AB_PASSIVE },  /* Revenge */
    { "Atol", CAbilityTreeOfLife, AB_PASSIVE },  /* Tree of Life upgrade ability */
    { "Awrp", CAbilityWarp, AB_PASSIVE | AB_INNATE },  /* Waygate ability */
    { "ANsl", CAbilityResurrection, AB_SPELL, SPELL_TARGET_NONE },  /* Soul Preservation */
    { "ANfd", CAbilityFingerOfDeath, AB_SPELL, SPELL_TARGET_UNIT },  /* Finger of Death */
    { "ANdp", CAbilityDarkPortal, AB_SPELL, SPELL_TARGET_POINT },  /* Dark Portal */
    { "ANrc", CAbilityRainOfChaos, AB_SPELL, SPELL_TARGET_POINT },  /* Rain of Chaos */
    { "ANr3", CAbilityRainOfChaos, AB_SPELL, SPELL_TARGET_POINT },  /* Rain of Chaos (button) */
    { "Achd", CAbilityCargoHold, AB_PASSIVE },  /* Cargo Hold Death */
    { "Asla", CAbilitySleepAlways, AB_PASSIVE | AB_INNATE },  /* Sleep Always */
    { "Advc", CAbilityCargoLoad, AB_COMMAND },  /* Devour Cargo */
    { "ANpi", CAbilityImmolation, AB_PASSIVE | AB_UPDATE },  /* Permanent Immolation */
    { "Apig", CAbilityImmolation, AB_PASSIVE | AB_UPDATE },  /* Permanent Immolation */
    { "Andt", CAbilityFarSight, AB_SPELL, SPELL_TARGET_POINT },  /* Reveal */
    { "ANin", CAbilityInferno, AB_SPELL, SPELL_TARGET_POINT },  /* Inferno */
    { "Anhe", CAbilityHeal, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Heal (creep) */
    { "ACtc", CAbilityThunderClap, AB_SPELL },  /* Slam */
    { "ACtb", CAbilityThunderBolt, AB_SPELL, SPELL_TARGET_UNIT },  /* Hurl Boulder */
    { "Afzy", CAbilityFrenzy, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Frenzy */
    { "ACdv", CAbilityDevour, AB_SPELL, SPELL_TARGET_UNIT },  /* Devour (creep) */
    { "ACsp", CAbilityCreepSleep, AB_PASSIVE | AB_INNATE },  /* Natural creep sleep */
    { "Asod", CAbilityRaiseDead, AB_SPELL },  /* Spawn Skeleton */
    { "Assp", CAbilityForceOfNature, AB_SPELL },  /* Spawn Spiderlings */
    { "Aspd", CAbilityForceOfNature, AB_SPELL },  /* Spawn Spiders */
    { "AOac", CAbilityCommandAura, AB_PASSIVE },  /* Command Aura */
    { "ACad", CAbilityAnimateDead, AB_SPELL },  /* Animate Dead (creep) */
    { "ACrn", CAbilityReincarnation, AB_PASSIVE },  /* Reincarnation (creep) */
    { "Adda", CAbilityDeathDamageAoe, AB_PASSIVE },  /* AOE damage upon death */
    { "Agho", CAbilityGhost, AB_PASSIVE },  /* Ghost */
    { "Aeth", CAbilityGhostVisible, AB_PASSIVE },  /* Ghost */
    { "Amin", CAbilityLandMine, AB_PASSIVE | AB_INNATE },  /* Mine - exploding */
    { "Apiv", CAbilityPermanentInvisibility, AB_PASSIVE | AB_INNATE },  /* Permanent Invisibility */
    { "Awan", CAbilityWander, AB_PASSIVE | AB_INNATE },  /* Wander */
    /* Aarm is registered with the explicit regeneration family below. */
    { "Asid", CAbilitySellItem, AB_PASSIVE },  /* Sell Items */
    { "Asud", CAbilitySellUnit, AB_PASSIVE },  /* Sell Units */

    /* NightElfAbilityStrings.txt */
    { "Avng", CAbilityVengeance, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Spirit of Vengeance */
    { "Amfl", CAbilityManaFlare, AB_SPELL | AB_TOGGLE | AB_UPDATE | AB_STATUS_EVENTS, SPELL_TARGET_NONE, mana_flare_orders },  /* Mana Flare */
    { "Apsh", CAbilityPhaseShift, AB_SPELL | AB_AUTOCAST },  /* Phase Shift */
    { "Aetl", CAbilityEthereal, AB_PASSIVE },  /* Ethereal */
    { "Agra", CAbilityGrabTree, AB_SPELL, SPELL_TARGET_POINT, grabtree_orders },  /* War Club */
    { "Assk", CAbilityHardenedSkin, AB_PASSIVE },  /* Hardened Skin */
    { "Arsk", CAbilityResistantSkin, AB_PASSIVE },  /* Resistant Skin */
    { "Atau", CAbilityTaunt, AB_SPELL },  /* Taunt */
    { "Amgl", CAbilityMoonGlaive, AB_PASSIVE | AB_INNATE },  /* Moon Glaive */
    { "Aspo", CAbilitySlowPoison, AB_PASSIVE | AB_INNATE },  /* Slow Poison */
    { "Ashm", CAbilityShadowMeld, AB_PASSIVE | AB_UPDATE | AB_INNATE | AB_SPELL, SPELL_TARGET_NONE, hide_orders },  /* Shadow Meld */
    { "Ahid", CAbilityShadowMeldAkama, AB_PASSIVE | AB_UPDATE | AB_INNATE | AB_SPELL, SPELL_TARGET_NONE, hide_orders },  /* Shadow Meld (Akama) */
    { "Aesn", CAbilitySentinel, AB_SPELL, SPELL_TARGET_POINT },  /* Sentinel: one owl per Huntress, on a tree */
    { "Adtn", CAbilityDetonate, AB_SPELL, SPELL_TARGET_POINT },  /* Detonate */
    { "Abrf", CAbilityMetamorphosis, AB_SPELL },  /* Bear Form */

    { "Aadm", CAbilityAbolishMagic, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_POINT },  /* Abolish Magic */
    { "Amim", CAbilityPassive, AB_PASSIVE },  /* Spell Immunity */
    { "Ault", CAbilityPassive, AB_PASSIVE },  /* Ultravision */
    { "Acoa", CAbilityCoupleArcher, AB_SPELL, SPELL_TARGET_UNIT },  /* Mount Hippogryph */
    { "Acoh", CAbilityCoupleHippogryph, AB_SPELL, SPELL_TARGET_UNIT },  /* Pick up Archer */
    { "Adec", CAbilityDecouple, AB_SPELL, SPELL_TARGET_NONE },  /* Dismount */
    { "Acor", CAbilityCorrosiveBreath, AB_PASSIVE },  /* Corrosive Breath */
    { "AEst", CAbilityScout, AB_SPELL, SPELL_TARGET_NONE },  /* Scout */
    { "Acyc", CAbilityCyclone, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Cyclone */
    { "ACcy", CAbilityCyclone, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Cyclone (creep) */
    { "SCc1", CAbilityCyclone, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Cyclone (Cenarius) */
    { "Alit", CAbilityLightningAttack, AB_PASSIVE },  /* Lightning Attack */

    /* OrcAbilityStrings.txt */
    { "Abof", CAbilityBallsOfFire, AB_PASSIVE },  /* Burning Oil */
    { "Absk", CAbilityFrenzy, AB_SPELL, SPELL_TARGET_NONE },  /* Berserk */
    { "Arbr", CAbilityPassive, AB_PASSIVE },  /* Reinforced Burrows Upgrade */
    { "Aast", CAbilityAncestralSpirit, AB_SPELL, SPELL_TARGET_NONE },  /* Ancestral Spirit */
    { "Adch", CAbilityDispelMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Disenchant */
    { "Acpf", CAbilitySpiritWalkerForm, AB_SPELL, SPELL_TARGET_NONE, spirit_walker_form_orders },  /* Corporeal Form */
    { "Aetf", CAbilitySpiritWalkerForm, AB_SPELL, SPELL_TARGET_NONE, spirit_walker_form_orders },  /* Ethereal Form */
    { "Aspl", CAbilitySpiritLink, AB_SPELL, SPELL_TARGET_UNIT },  /* Spirit Link */
    { "Aspp", CAbilityItemSpiritLink, AB_ITEM | AB_POWERUP }, /* Rune of Spirit Link (code=Aspl) */
    { "Aliq", CAbilityLiquidFire, AB_PASSIVE },  /* Liquid Fire */
    { "Auco", CAbilityUnstableConcoction, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Unstable Concoction */
    { "Acha", CAbilityChaos, AB_PASSIVE },  /* Chaos */
    { "Achl", CAbilityCargoLoad, AB_COMMAND },  /* Chaos Cargo Load */
    { "Awar", CAbilityPulverize, AB_PASSIVE },  /* Pulverize */
    { "Aens", CAbilityEnsnare, AB_SPELL | AB_UPDATE, SPELL_TARGET_UNIT },  /* Ensnare */
    { "Adev", CAbilityDevour, AB_SPELL, SPELL_TARGET_UNIT },  /* Devour */
    { "Aprg", CAbilityPurge, AB_SPELL, SPELL_TARGET_UNIT },  /* Purge */
    { "Apg2", CAbilityPurge, AB_SPELL, SPELL_TARGET_UNIT },  /* Purge (TFT melee; DataD/DataE pause) */
    { "Alsh", CAbilityLightningShield, AB_SPELL, SPELL_TARGET_UNIT },  /* Lightning Shield */
    { "Aeye", CAbilityEvilEye, AB_SPELL, SPELL_TARGET_POINT },  /* Sentry Ward */
    { "Asta", CAbilityStasisTrap, AB_SPELL, SPELL_TARGET_POINT },  /* Stasis Trap */
    { "Ahwd", CAbilityHealingWard, AB_SPELL, SPELL_TARGET_POINT },  /* Healing Ward */
    { "Aoar", CAbilityAuraRegenLife, AB_PASSIVE | AB_INNATE },  /* Healing Ward Aura */
    { "Aven", CAbilityPoisonAttack, AB_PASSIVE },  /* Envenomed Spears */
    { "Apoi", CAbilityPoisonAttack, AB_PASSIVE },  /* Poison Sting */
    { "Apo2", CAbilityPoisonAttack, AB_PASSIVE },  /* Orb of Venom (Poison Attack) */
    { "Aspi", CAbilitySpiked, AB_PASSIVE },  /* Spiked Barricades */
    { "Asal", CAbilitySalvage, AB_PASSIVE },  /* Pillage */
    { "Aakb", CAbilityWarDrums, AB_PASSIVE },  /* War Drums */

    /* UndeadAbilityStrings.txt */
    { "Arpb", CAbilityReplenish, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Replenish */
    { "Arpl", CAbilityReplenishLife, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_NONE, replenish_life_orders },  /* Essence of Blight */
    { "Arpm", CAbilityReplenishMana, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_NONE, replenish_mana_orders },  /* Spirit Touch */
    { "Aexh", CAbilityExhumeCorpses, AB_PASSIVE | AB_UPDATE },  /* Exhume Corpses */
    { "Aave", CAbilityMetamorphosis, AB_SPELL },  /* Destroyer Form */
    { "Afak", CAbilityFlamingArrows, AB_SPELL | AB_TOGGLE | AB_AUTOCAST },  /* Orb of Annihilation */
    { "Advm", CAbilityDispelMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Devour Magic */
    { "Aabr", CAbilityAuraRegenLife, AB_PASSIVE | AB_INNATE },  /* Aura of Blight */
    { "Aabs", CAbilityAbsorb, AB_SPELL, SPELL_TARGET_UNIT },  /* Absorb Mana */
    { "Abur", CAbilityCryptFiendBurrow, AB_SPELL, SPELL_TARGET_NONE, crypt_fiend_burrow_orders },  /* Crypt Fiend Burrow */
    { "Amtc", CAbilityCargoHold, AB_PASSIVE },  /* Cargo Hold */
    { "Atru", CAbilityTrueSight, AB_PASSIVE },  /* True Sight */
    { "Auns", CAbilityUnsummon, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT },  /* Unsummon Building */
    { "Agyd", CAbilityGraveyard, AB_PASSIVE | AB_UPDATE },  /* Create Corpse */
    { "Alam", CAbilitySacrifice, AB_SPELL, SPELL_TARGET_UNIT },  /* Sacrifice (Acolyte) */
    { "Asac", CAbilitySacrifice, AB_SPELL, SPELL_TARGET_UNIT },  /* Sacrifice (Sacrificial Pit) */
    { "Acan", CAbilityCannibalize, AB_SPELL | AB_CHANNEL },  /* Cannibalize */
    { "Aspa", CAbilitySpiderAttack, AB_PASSIVE },  /* Spider Attack */
    { "Aweb", CAbilityWeb, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Web */
    { "Astn", CAbilityStoneForm, AB_SPELL, SPELL_TARGET_NONE, stone_form_orders },  /* Stone Form */
    { "Amel", CAbilityCargoLoad, AB_COMMAND | AB_AUTOCAST },  /* Get Corpse */
    { "Amed", CAbilityCargoDrop, AB_COMMAND },  /* Drop Corpse */
    { "Aapl", CAbilityDiseaseCloud, AB_PASSIVE | AB_UPDATE },  /* Disease Cloud */
    { "Apts", CAbilityDiseaseCloud, AB_PASSIVE | AB_UPDATE },  /* Disease Cloud */
    { "Afrb", CAbilityFrostNova, AB_SPELL, SPELL_TARGET_UNIT },  /* Frost Breath */
    { "Afra", CAbilityColdArrows, AB_SPELL | AB_TOGGLE | AB_AUTOCAST },  /* Frost Attack */
    { "Afrz", CAbilityPassive, AB_PASSIVE },  /* Freezing Breath: Frost Wyrm attacks disable enemy buildings */
    { "Arai", CAbilityRaiseDead, AB_SPELL | AB_AUTOCAST },  /* Raise Dead */
    { "Auhf", CAbilityUnholyFrenzy, AB_SPELL, SPELL_TARGET_UNIT },  /* Unholy Frenzy */
    { "Acrs", CAbilityCurse, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Curse */
    { "Aams", CAbilityAntiMagicShell, AB_SPELL, SPELL_TARGET_UNIT },  /* Anti-magic Shell */
    { "Aam2", CAbilityAntiMagicShell, AB_SPELL, SPELL_TARGET_UNIT },  /* Anti-magic Shell (Magic Resistance) */
    { "Apos", CAbilityPossession, AB_SPELL, SPELL_TARGET_UNIT },  /* Possession */
    { "Aps2", CAbilityPossessionTwo, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT },  /* Possession (Channeling) */
    { "Acri", CAbilityCripple, AB_SPELL, SPELL_TARGET_UNIT },  /* Cripple */

    /* No AbilityStrings source file */
    { "AIgf", CAbilityItemGlyphUpgrade, AB_ITEM | AB_POWERUP }, /* Glyph of Fortification */
    { "AIgu", CAbilityItemGlyphUpgrade, AB_ITEM | AB_POWERUP }, /* Glyph of Ultravision */
    { "AIgl", CAbilityItemGlyphUpgrade, AB_ITEM | AB_POWERUP }, /* Legacy Glyph alias */
    // TODO: AIrg a_unknown  /* Potion of Life Regen — CAbility [ITEM] other */
    { "ANsu", CAbilitySubmergeMyrmidon, AB_SPELL | AB_TOGGLE, SPELL_TARGET_NONE, submerge_orders },  /* Submerge (Myrmidon) */
    { "AOwd", CAbilitySerpentWard, AB_SPELL, SPELL_TARGET_POINT },  /* Shadow Hunter - Serpent Ward */
    { "Aimp", CAbilityPassive, AB_PASSIVE },  /* Impaling Bolt / Vorpal Blades (Repb) */
    { "Ansp", CAbilityNeutralSpell, AB_PASSIVE },  /* Neutral Spies */

    /* Extra AbilityData aliases of registered parents; poll code= before mapping. */
    { "ACac", CAbilityCommandAura, AB_PASSIVE },  /* Aura - Command (Creep) */
    { "ACah", CAbilityCreepAura, AB_PASSIVE },  /* Thorns Aura (creep) */
    { "ACam", CAbilityAntiMagicShell, AB_SPELL, SPELL_TARGET_UNIT },  /* Anti-magic Shield (creep) */
    { "ACps", CAbilityPossession, AB_SPELL, SPELL_TARGET_UNIT },  /* Possession (creep) */
    { "ACat", CAbilityCreepAura, AB_PASSIVE },  /* Aura - Trueshot (Creep) */
    { "ACav", CAbilityCreepAura, AB_PASSIVE },  /* Aura - Devotion (Creep) */
    { "ACba", CAbilityCreepAura, AB_PASSIVE },  /* Aura - Brilliance (creep) */
    { "ACbb", CAbilityBloodlust, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Bloodlust (creep, Hotkey B) */
    { "ACbc", CAbilityBreathOfFire, AB_SPELL, SPELL_TARGET_POINT },  /* Breath of Fire (Creep) */
    { "ACbh", CAbilityBash, AB_PASSIVE },  /* Bash (creep) */
    { "ACbk", CAbilityBlackArrow, AB_SPELL | AB_TOGGLE | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Black Arrow (melee, creep) */
    { "ACbl", CAbilityBloodlust, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Bloodlust (Creep) */
    { "ACbn", CAbilityBanish, AB_SPELL, SPELL_TARGET_UNIT },  /* Banish (Creep) */
    { "ACbz", CAbilityBlizzard, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Blizzard (creep) */
    { "ACcb", CAbilityThunderBolt, AB_SPELL, SPELL_TARGET_UNIT },  /* Frost Bolt */
    { "ACce", CAbilityCleavingAttack, AB_PASSIVE },  /* Cleaving Attack (Creep) */
    { "ACch", CAbilityCharm, AB_SPELL, SPELL_TARGET_UNIT },  /* Charm */
    { "ACcl", CAbilityChainLightning, AB_SPELL, SPELL_TARGET_UNIT },  /* Chain Lightning (creep) */
    { "ACcn", CAbilityCannibalize, AB_SPELL | AB_CHANNEL },  /* Cannibalize (creep) */
    { "ACcr", CAbilityCripple, AB_SPELL, SPELL_TARGET_UNIT },  /* Cripple (creep) */
    { "ACcs", CAbilityCurse, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Curse (creep) */
    { "ACct", CAbilityCreepAura, AB_PASSIVE },  /* Critical Strike (creep) */
    { "ACcw", CAbilityColdArrows, AB_SPELL | AB_TOGGLE | AB_AUTOCAST },  /* Cold Arrows (creep) */
    { "ACd2", CAbilityAbolishMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Abolish Magic (Creep, 1,2 pos) */
    { "ACdc", CAbilityDeathCoil, AB_SPELL, SPELL_TARGET_UNIT },  /* Death Coil (creep) */
    { "ACde", CAbilityDispelMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Devour Magic (creep) */
    { "ACdm", CAbilityAbolishMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Abolish Magic (Creep) */
    { "ACdr", CAbilityDrainNeutral, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT },  /* Drain Life (Creep) */
    { "ACds", CAbilityDivineShield, AB_SPELL },  /* Divine Shield (creep) */
    { "ACen", CAbilityEnsnare, AB_SPELL | AB_UPDATE, SPELL_TARGET_UNIT },  /* Ensnare (Creep) */
    { "ACes", CAbilityCreepAura, AB_PASSIVE },  /* Evasion (creep 100%) */
    { "ACev", CAbilityCreepAura, AB_PASSIVE },  /* Evasion (creep) */
    { "ACf2", CAbilityFrostArmor, AB_SPELL | AB_STATUS_EVENTS | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Frost Armor (creep, autocast) */
    { "ACf3", CAbilityFingerOfDeath, AB_SPELL, SPELL_TARGET_UNIT },  /* Finger of Pain (2,1 Button) */
    { "ACfa", CAbilityFrostArmor, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Frost Armor (creep, old) */
    { "ACfb", CAbilityFireBolt, AB_SPELL, SPELL_TARGET_UNIT },  /* Fire Bolt (creep) */
    { "ACfd", CAbilityFingerOfDeath, AB_SPELL, SPELL_TARGET_UNIT },  /* Finger of Pain */
    { "ACff", CAbilityFaerieFire, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Faerie Fire (creep) */
    { "ACfl", CAbilityForkedLightning, AB_SPELL, SPELL_TARGET_UNIT },  /* Forked Lightning (creep) */
    { "ACfn", CAbilityFrostNova, AB_SPELL, SPELL_TARGET_UNIT },  /* Frost Nova (creep) */
    { "ACfr", CAbilityForceOfNature, AB_SPELL },  /* Force of Nature (creep) */
    { "ACfs", CAbilityFlameStrikeNeutral, AB_SPELL, SPELL_TARGET_POINT },  /* Flame Strike (Creep) */
    { "AChv", CAbilityHealingWave, AB_SPELL, SPELL_TARGET_UNIT },  /* Healing Wave (Creep) */
    { "AChw", CAbilityHealingWard, AB_SPELL, SPELL_TARGET_POINT },  /* Healing Ward (creep) */
    { "AChx", CAbilityHex, AB_SPELL, SPELL_TARGET_UNIT },  /* Hex (Creep) */
    { "ACif", CAbilityInnerFire, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Inner Fire (Creep) */
    { "ACim", CAbilityImmolation, AB_SPELL | AB_TOGGLE },  /* Immolation (creep) */
    { "ACls", CAbilityLightningShield, AB_SPELL, SPELL_TARGET_UNIT },  /* Lightning Shield (creep) */
    { "ACm2", CAbilityMagicImmunity, AB_PASSIVE },  /* Magic Immunity (Archimonde) */
    { "ACm3", CAbilityMagicImmunity, AB_PASSIVE },  /* Magic Immunity (Dragons) */
    { "ACmi", CAbilityCreepAura, AB_PASSIVE },  /* Magic Immunity (Creep) */
    { "ACmo", CAbilityMonsoon, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Monsoon (creep) */
    { "ACmp", CAbilityImpale, AB_SPELL, SPELL_TARGET_POINT },  /* Impale (Creep) */
    { "ACnr", CAbilityAuraRegenLife, AB_PASSIVE },  /* Neutral Regen (health only) */
    { "ACpa", CAbilityParasiteCampaign, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Parasite (eredar) */
    { "ACpu", CAbilityPurge, AB_SPELL, SPELL_TARGET_UNIT },  /* Purge (Creep) */
    { "ACpv", CAbilityPulverize, AB_PASSIVE },  /* Pulverize (Sea Giant) */
    { "ACr1", CAbilityRoar, AB_SPELL },  /* Roar (Skeletal Orc) */
    { "ACr2", CAbilityRejuvination, AB_SPELL, SPELL_TARGET_UNIT },  /* Rejuvenation (Furbolg) */
    { "ACrd", CAbilityRaiseDead, AB_SPELL | AB_AUTOCAST },  /* Raise Dead (Creep) */
    { "ACrf", CAbilityRainOfFire, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Rain of Fire (creep) */
    { "ACrg", CAbilityRainOfFire, AB_SPELL | AB_CHANNEL, SPELL_TARGET_POINT },  /* Rain of Fire (creep, greater) */
    { "ACrj", CAbilityRejuvination, AB_SPELL, SPELL_TARGET_UNIT },  /* Rejuvenation (creep) */
    { "ACrk", CAbilityResistantSkin, AB_PASSIVE },  /* Resistant Skin (creep) */
    { "ACro", CAbilityRoar, AB_SPELL },  /* Roar (creep) */
    { "ACs9", CAbilitySpiritWolf, AB_SPELL },  /* Feral Spirit (creep - pig) */
    { "ACsf", CAbilitySpiritWolf, AB_SPELL },  /* Feral Spirit (creep) */
    { "ACsh", CAbilityShockwave, AB_SPELL, SPELL_TARGET_POINT },  /* Shockwave (Creep) */
    { "ACsi", CAbilitySilence, AB_SPELL, SPELL_TARGET_POINT },  /* Silence (Creep) */
    { "ACsk", CAbilityResistantSkin, AB_PASSIVE },  /* Resistant Skin (3,1 pos, creep) */
    { "ACsm", CAbilityDrain, AB_SPELL | AB_CHANNEL, SPELL_TARGET_UNIT },  /* Siphon Mana (Creep) */
    { "ACss", CAbilityShadowStrike, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Shadow Strike (Creep) */
    { "ACst", CAbilityShockwave, AB_SPELL, SPELL_TARGET_POINT },  /* Shockwave (Trap) */
    { "ACsw", CAbilitySlow, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Slow (Creep) */
    { "ACt2", CAbilityThunderClap, AB_SPELL },  /* Thunder Clap (Thunder Lizard) */
    { "ACua", CAbilityCreepAura, AB_PASSIVE },  /* Unholy Aura (creep) */
    { "ACuf", CAbilityUnholyFrenzy, AB_SPELL, SPELL_TARGET_UNIT },  /* Unholy Frenzy (creep) */
    { "ACvp", CAbilityCreepAura, AB_PASSIVE },  /* Vampiric Aura (creep) */
    { "ACvs", CAbilityPoisonAttack, AB_PASSIVE },  /* Venom Spears (Creep) */
    { "ACwb", CAbilityWeb, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Web (creep) */
    { "ACwe", CAbilityWaterElemental, AB_SPELL },  /* Summon Sea Elemental */
    { "AHta", CAbilityFarSight, AB_SPELL, SPELL_TARGET_POINT },  /* Reveal (Arcane Tower) */
    { "ANak", CAbilityOrbAnnihilation, AB_PASSIVE },  /* Orb of Annihilation (Quill Spray) */
    { "ANb2", CAbilityBash, AB_PASSIVE },  /* Bash (maul, SP Bear, level 3) */
    { "ANbh", CAbilityBash, AB_PASSIVE },  /* Bash (Beastmaster Bear) */
    { "ANbl", CAbilityBlink, AB_SPELL, SPELL_TARGET_POINT },  /* Blink (Beastmaster Bear) */
    { "ANfa", CAbilityColdArrows, AB_SPELL | AB_TOGGLE | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Sea Witch - Frost Arrows */
    { "ANre", CAbilityAuraRegenMana, AB_PASSIVE },  /* Neutral Regen (mana only) */
    { "ANrn", CAbilityReincarnation, AB_PASSIVE },  /* Mannoroth - Reincarnation */
    { "ANta", CAbilityTaunt, AB_SPELL },  /* Taunt (Creep) */
    { "ANtr", CAbilityTrueSight, AB_PASSIVE },  /* Detect (War Eagle) */
    { "ANwk", CAbilityWindWalk, AB_SPELL | AB_COOLDOWN_ON_STATUS_REMOVE | AB_STATUS_EVENTS },  /* Wind Walk */
    { "Aap1", CAbilityDiseaseCloud, AB_PASSIVE | AB_UPDATE },  /* Aura - Plague (Abomination) */
    { "Aap2", CAbilityDiseaseCloud, AB_PASSIVE | AB_UPDATE },  /* Aura - Plague (Plague Ward) */
    { "Aap3", CAbilityDiseaseCloud, AB_PASSIVE | AB_UPDATE },  /* Aura - Plague (Creep) */
    { "Aap4", CAbilityDiseaseCloud, AB_PASSIVE | AB_UPDATE },  /* Aura - Plague (Creep gfx) */
    { "SCae", CAbilityCreepAura, AB_PASSIVE },  /* Aura - Endurance (Creep) */
    { "SCva", CAbilityAuraRegenLife, AB_PASSIVE },  /* Vampiric attack */
    { "Adsm", CAbilityDispelMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Dispel Magic (creep) */
    { "Adcn", CAbilityDispelMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Disenchant (new) */
    { "Ache", CAbilityDispelMagic, AB_SPELL, SPELL_TARGET_POINT },  /* Chain Dispel (creep) */
    { "Acht", CAbilityHowlOfTerror, AB_SPELL },  /* Howl of Terror */
    { "Acn2", CAbilityCannibalize, AB_SPELL | AB_CHANNEL },  /* Cannibalize (Abomination) */
    { "Acdb", CAbilityDrunkenBrawler, AB_PASSIVE },  /* Chen - Drunken Brawler */
    { "Aco2", CAbilityCoupleInstant, AB_SPELL, SPELL_TARGET_NONE },  /* Couple Instant (Archer) */
    { "Aco3", CAbilityCoupleInstant, AB_SPELL, SPELL_TARGET_NONE },  /* Couple Instant (Hippogryph) */
    { "Adt1", CAbilityDetector, AB_PASSIVE },  /* Detect (Sentry Ward) */
    { "Adtg", CAbilityTrueSight, AB_PASSIVE },  /* Detect (general) */
    { "Afa2", CAbilityFaerieFire, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Faerie Fire */
    { "Afbt", CAbilityFeedback, AB_PASSIVE },  /* Feedback (Arcane Tower) */
    { "Anh1", CAbilityHeal, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Heal (Creep Normal) */
    { "Anh2", CAbilityHeal, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT },  /* Heal (Creep High) */
    { "Ansk", CAbilityHardenedSkin, AB_PASSIVE },  /* Hardened Skin (Naga Turtle) */
    { "Aihn", CAbilityInventory, AB_PASSIVE },  /* Inventory (2 slot unit) Human */
    { "Aion", CAbilityInventory, AB_PASSIVE },  /* Inventory (2 slot unit) Orc */
    { "Aiun", CAbilityInventory, AB_PASSIVE },  /* Inventory (2 slot unit) Undead */
    { "Aien", CAbilityInventory, AB_PASSIVE },  /* Inventory (2 slot unit) Night Elf */
    { "Apak", CAbilityInventory, AB_PASSIVE },  /* Inventory (Pack Mule) */
    { "Amb2", CAbilityManaBattery, AB_SPELL, SPELL_TARGET_UNIT },  /* Mana Battery (Obsidian Statue) */
    { "Ambb", CAbilityManaBurn, AB_SPELL, SPELL_TARGET_UNIT },  /* Mana Burn (Hotkey B) */
    { "Ambd", CAbilityManaBurn, AB_SPELL, SPELL_TARGET_UNIT },  /* Mana Burn (demon) */
    { "Amnb", CAbilityManaBurn, AB_SPELL, SPELL_TARGET_UNIT },  /* Mana Burn (demon) */
    { "Ara2", CAbilityRoar, AB_SPELL },  /* Roar */
    { "Argd", CAbilityReturn, AB_COMMAND },  /* Return (Gold) */
    { "Argl", CAbilityReturn, AB_COMMAND },  /* Return (Gold & Lumber) */
    { "Arlm", CAbilityReturn, AB_COMMAND },  /* Return (Lumber) */
    { "Aro1", CAbilityRoot, AB_COMMAND | AB_UPDATE, SPELL_TARGET_NONE, ancient_root_orders },  /* Root (Ancients) */
    { "Aro2", CAbilityRoot, AB_COMMAND | AB_UPDATE, SPELL_TARGET_NONE, ancient_root_orders },  /* Root (Ancient Protector) */
    { "Awfb", CAbilityFireBolt, AB_SPELL, SPELL_TARGET_UNIT },  /* Fire Bolt (warlock) */
    { "Awrg", CAbilityStomp, AB_SPELL },  /* War Stomp (sea giant) */
    { "Awrh", CAbilityStomp, AB_SPELL },  /* War Stomp (hydra) */
    { "Awrs", CAbilityStomp, AB_SPELL },  /* War Stomp (creep) */
    { "Sca1", CAbilityPassive, AB_PASSIVE },  /* Chaos (Grunt) */
    { "Sca2", CAbilityPassive, AB_PASSIVE },  /* Chaos (Raider) */
    { "Sca3", CAbilityPassive, AB_PASSIVE },  /* Chaos (Shaman) */
    { "Sca4", CAbilityPassive, AB_PASSIVE },  /* Chaos (Kodo) */
    { "Sca5", CAbilityPassive, AB_PASSIVE },  /* Chaos (Peon) */
    { "Sca6", CAbilityPassive, AB_PASSIVE },  /* Chaos (Grom) */
    { "Sch2", CAbilityCargoHold, AB_PASSIVE },  /* Cargo Hold (Meat Wagon) */
    { "Sch3", CAbilityCargoHold, AB_PASSIVE },  /* Cargo Hold (Transport) */
    { "Sch4", CAbilityCargoHold, AB_PASSIVE },  /* Cargo Hold (Tank) */
    { "Sch5", CAbilityCargoHold, AB_PASSIVE },  /* Cargo Hold (Ship) */
    { "Scri", CAbilityCripple, AB_SPELL, SPELL_TARGET_UNIT },  /* Cripple (Warlock) */
    { "Sdro", CAbilityCargoDrop, AB_COMMAND },  /* Drop */
    { "Slo2", CAbilityCargoLoad, AB_COMMAND },  /* Load (Entangled Gold Mine) */
    { "Slo3", CAbilityCargoLoad, AB_COMMAND },  /* Load (Navies) */
    { "Sloa", CAbilityCargoLoad, AB_COMMAND },  /* Load (Burrow) */
    { "Stpm", CAbilityCargoLoad, AB_COMMAND },  /* Pilot Tank (Mortar Team) */
    { "Stpr", CAbilityCargoLoad, AB_COMMAND },  /* Pilot Tank (Rifleman) */
    { "Suhf", CAbilityUnholyFrenzy, AB_SPELL, SPELL_TARGET_UNIT },  /* Unholy Frenzy (Warlock) */
    { "Sbtl", CAbilityBattlestations, AB_COMMAND },  /* Battlestations (Chaos) */
    { "Sbsk", CAbilityPassive, AB_PASSIVE },  /* Berserker Upgrade */
    { "AIcy", CAbilityCyclone, AB_SPELL | AB_STATUS_EVENTS, SPELL_TARGET_UNIT },  /* Item Cyclone */
    { "AIsw", CAbilityEvilEye, AB_SPELL, SPELL_TARGET_POINT },  /* Sentry Ward (item; code=Aeye) */
    { "APwt", CAbilityItemWatcherWard, AB_ITEM | AB_POWERUP },  /* Rune of the Watcher (code=Aeye) */
    { "AIxs", CAbilityAntiMagicShellInstant, AB_SPELL, SPELL_TARGET_UNIT },  /* Item Anti-magic Shield */
    { "Amgr", CAbilityMoonGlaive, AB_PASSIVE | AB_INNATE },  /* Moon Glaive (Naisha) */
    { "Asds", CAbilitySelfDestruct, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_POINT },  /* Kaboom! */
    { "Asdg", CAbilitySelfDestruct, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_POINT },  /* Kaboom! (Clockwerk Goblins) */
    { "Asd2", CAbilitySelfDestruct, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_POINT },  /* Kaboom! 2 (Clockwerk Goblins) */
    { "Asd3", CAbilitySelfDestruct, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_POINT },  /* Kaboom! 3 (Clockwerk Goblins) */
    { "Srtt", CAbilityPassive, AB_PASSIVE },  /* Tank Upgrade */
    /* END GENERATED TODO ABILITIES */

    /* Passive regeneration base codes remain explicit outside generated TODOs. */
    { "Abar", CAbilityBarkskin, AB_SPELL | AB_AUTOCAST, SPELL_TARGET_UNIT, barkskin_orders },  /* Barkskin */
    { "Aarm", CAbilityAuraRegenMana, AB_PASSIVE },  /* Mana Regeneration Aura */
};

/* Build a compact unique procedure list once, rather than scan the whole registry per unit tick. */
static abilityProc_t ability_updates[sizeof(abilitylist) / sizeof(abilitylist[0])];
static uint32_t num_updates;
static abilityitem_t innate_items[sizeof(abilitylist) / sizeof(abilitylist[0])];
static uint32_t num_innate;
static abilityProc_t ability_index_procs[sizeof(abilitylist) / sizeof(abilitylist[0])];
static uint32_t ability_index_values[sizeof(abilitylist) / sizeof(abilitylist[0])];
static uint32_t num_ability_index_procs;

/* ROC/TFT physical data columns are normalized by the AbilityData DDX schema. */
float AB_Data(cstring_t classname, uint32_t level, uint32_t index) {
    abilityLevel_t const *row = G_AbilityLevel(FS_SLKKey(classname), level);
    index = MAX(1, MIN(index, 9));
    return row->data[index - 1].number;
}

uint32_t AB_DataId(cstring_t classname, uint32_t level, uint32_t index) {
    abilityLevel_t const *row = G_AbilityLevel(FS_SLKKey(classname), level);
    index = MAX(1, MIN(index, 9));
    return row->data[index - 1].id;
}

/* Order names belong to their ability, including orders for preplaced alternate forms. */
ability_t const *FindAbilityByOrder(cstring_t order) {
    if (!order) return NULL;
    FOR_LOOP(i, game.num_abilities) {
        ability_t const *ability = abilitylist + i;
        if (!ability->orders || !ability->proc) continue;
        for (cstring_t const *name = ability->orders; *name; name++)
            if (!strcmp(*name, order)) return ability;
    }
    return NULL;
}

/* This is a conservative negative check, not an ability cache. UnitAddAbility,
 * UnitRemoveAbility, morphs, hero ranks, and custom unit data can change between
 * successive ticks (or after loading). False positives are harmless: the owner
 * procedure still validates the full ability state. An active hero slot might
 * resolve to this code through a custom AbilityData parent, so do not reject it
 * based on the slot's literal rawcode. */
static bool update_may_have_ability(edict_t const *ent, uint32_t code) {
    char name[5] = {0};
    cstring_t native;
    if (!ent || !code) return false;
    FOR_LOOP(i, (ent->unit_state ? MAX_HERO_ABILITIES : 0))
        if (ent->unit_state->ranks[i].level) return true;
    FOR_LOOP(i, (ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0)) {
        uint32_t const alias = ent->unit_state->overrides.added[i];
        if (alias && (alias == code || G_AbilityCode(alias) == code)) return true;
    }
    native = ent->data.UnitAbilities ? ent->data.UnitAbilities->abilList : NULL;
    if (!native) return false;
    memcpy(name, &code, 4);
    /* Keep the cheap common exact-code check. Custom authored aliases can
     * inherit an update callback through AbilityData, so resolve list tokens
     * when no literal match exists. These checks only admit extra callbacks;
     * the owner procedure still validates current ownership and state. */
    if (strstr(native, name)) return true;
    PARSE_LIST(native, token, parse_segment) {
        uint32_t alias = 0;
        if (strlen(token) != 4) continue;
        memcpy(&alias, token, sizeof(alias));
        if (G_AbilityCode(alias) == code) return true;
    }
    if (G_InventoryCanUseItems((edict_t *)ent)) {
        FOR_LOOP(slot, G_InventoryCapacity(ent)) {
            edict_t *item = G_InventoryItem((edict_t *)ent, slot);
            cstring_t abilities = item ? G_ItemAbilityList(item) : NULL;
            if (!abilities) continue;
            PARSE_LIST(abilities, token, parse_segment) {
                uint32_t alias = 0;
                if (strlen(token) != 4) continue;
                memcpy(&alias, token, sizeof(alias));
                if (alias == code || G_AbilityCode(alias) == code) return true;
            }
        }
    }
    return false;
}

/* Shadow Meld has two registered update procedures, both of which make several
 * hero/skill lookups even on ordinary non-Night-Elf units. One conservative
 * check skips both when neither can own the unit. Retained state still
 * reaches the original handlers; explicit disable events own removal cleanup. */
static bool update_may_need_shadowmeld(edict_t const *ent) {
    if (!ent) return false;
    if (G_GetShadowMeld(ent)) return true;
    return update_may_have_ability(ent, MAKEFOURCC('A','s','h','m')) ||
           update_may_have_ability(ent, MAKEFOURCC('A','h','i','d'));
}

/* These guards only skip callbacks that cannot perform any work. Keep the
 * original registration order and leave generic passive updates unconditional.
 * All decisions are made on this tick; no per-edict derived cache to serialize
 * or invalidate after runtime ability changes and save/load. */
void S_RunAbilityUpdates(edict_t *ent) {
    bool shadow_checked = false, shadow_needed = false;
    FOR_LOOP(i, num_updates) {
        abilityProc_t const proc = ability_updates[i];
        if (proc == CAbilityShadowMeld || proc == CAbilityShadowMeldAkama) {
            if (!shadow_checked) {
                shadow_needed = update_may_need_shadowmeld(ent);
                shadow_checked = true;
            }
            if (!shadow_needed) continue;
        } else if (proc == CAbilityRavenForm && (!ent || !G_GetRaven(ent))) {
            continue; /* rise animation and height only exist with raven state */
        } else if (proc == CAbilityEnsnare && (!ent || !G_GetEnsnare(ent))) {
            continue; /* landing/rising height only exists with ensnare state */
        } else if (proc == CAbilityBlightGrowth && (!ent || !G_GetBlightGrowth(ent))) {
            continue; /* Abli initializes its state on A_UNIT_INIT/A_ENABLE */
        } else if (proc == CAbilityManaFlare && (!ent || !G_GetChannel(ent))) {
            continue; /* A_UPDATE only cancels an expired active channel */
        } else if (proc == CAbilityEntangledGoldMine && (!ent || !G_GetMineOverlay(ent))) {
            continue; /* gold income requires an established mine overlay */
        } else if (proc == CAbilityManaBattery && !S_MoonWellMayUpdate(ent)) {
            continue; /* skip unrelated native/custom abilities before owner lookup */
        } else if (proc == CAbilityGraveyard &&
                   !update_may_have_ability(ent, MAKEFOURCC('A','g','y','d'))) {
            continue;
        } else if (proc == CAbilityExhumeCorpses &&
                   !update_may_have_ability(ent, MAKEFOURCC('A','e','x','h'))) {
            continue;
        } else if (proc == CAbilityPhoenixMorphing &&
                   (!ent || ent->class_id != MAKEFOURCC('h','p','x','e') || !ent->phoenix_hatch_ms)) {
            continue;
        } else if (proc == CAbilityPhoenixFire &&
                   !update_may_have_ability(ent, MAKEFOURCC('A','p','x','f'))) {
            continue;
        }
        proc(ent, A_UPDATE, NULL);
    }
    S_UpdateUnitPassiveEffects(ent);
}

static intptr_t unit_dispatch_ability_code(edict_t *ent, abilityMsg_t msg, abilityCall_t const *payload,
                                           uint32_t code, uint32_t *seen, uint32_t *count,
                                           uint32_t capacity, bool require_skill) {
    abilityitem_t item;
    abilityCall_t invoke;
    char name[5] = {0};

    if (!ent || !code || !seen || !count) return ABILITY_ORDER_UNHANDLED;
    FOR_LOOP(i, *count) if (seen[i] == code) return ABILITY_ORDER_UNHANDLED;
    if (*count < capacity) seen[(*count)++] = code;
    if (require_skill) {
        memcpy(name, &code, 4);
        if (!G_ActorHasSkill(ent, name)) return ABILITY_ORDER_UNHANDLED;
    }
    item = S_AbilityItem(code);
    if (!item.ability) return ABILITY_ORDER_UNHANDLED;
    invoke = payload ? *payload : MAKE(abilityCall_t, 0);
    invoke.item = &item;
    return S_AbilityMessage(ent, msg, &invoke);
}

/* Route policy notifications only to abilities that opt in. Status data is
 * also used for numeric payloads, so it is not by itself an owner contract. */
intptr_t S_UnitStatusAbilityEvent(edict_t *ent, abilityMsg_t msg, abilityCall_t const *payload) {
    intptr_t result = 0;

    if (!ent) return 0;
    FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t *status = ent->unit_state->statuses + i;
        abilityitem_t item;
        abilityCall_t call;
        intptr_t handled;

        if (!status->level || !status->data) continue;
        item = S_AbilityItem(status->data);
        if (!item.ability || !(item.ability->flags & AB_STATUS_EVENTS)) continue;
        call = payload ? *payload : MAKE(abilityCall_t, 0);
        call.status.slot = status;
        call.status.ability = status->data;
        handled = item.ability->proc(ent, msg, &call);
        if (msg == A_ATTACK_DAMAGE_BONUS) result += handled;
        else result |= handled;
    }
    return result;
}

/* Dispatch lifecycle notifications to the unit's concrete authored abilities.
 * The active order is visited first, then innate hooks and AbilityData rows;
 * stop-first queries retain the owning procedure's result. */
static intptr_t unit_dispatch_authored_abilities(edict_t *ent, abilityMsg_t msg,
                                                 abilityCall_t const *payload, bool stop_first,
                                                 bool include_innate, bool include_channel) {
    uint32_t seen[MAX_ABILITIES * 2 + MAX_HERO_ABILITIES] = {0}, count = 0;
    uint32_t const capacity = sizeof(seen) / sizeof(*seen);
    bool handled = false;

    if (!ent) return ABILITY_ORDER_UNHANDLED;
    if (include_channel && msg == A_MOVE_LEAVE && G_GetChannel(ent) && G_GetChannel(ent)->code) {
        intptr_t const result = unit_dispatch_ability_code(ent, msg, payload, G_GetChannel(ent)->code,
                                                            seen, &count, capacity, false);
        if (msg == A_ISSUED_TARGET_ORDER && result != ABILITY_ORDER_UNHANDLED) return result;
        handled |= result != 0;
        if (stop_first && handled) return true;
    }
    if (include_innate) {
        FOR_LOOP(i, num_innate) {
            abilityitem_t const *item = innate_items + i;
            abilityCall_t invoke = payload ? *payload : MAKE(abilityCall_t, 0);
            intptr_t result;
            if (item->code) {
                bool duplicate = false;
                FOR_LOOP(k, count) if (seen[k] == item->code) { duplicate = true; break; }
                if (duplicate) continue;
                if (count < capacity) seen[count++] = item->code;
            }
            invoke.item = item;
            result = S_AbilityMessage(ent, msg, &invoke);
            if (msg == A_ISSUED_TARGET_ORDER && result != ABILITY_ORDER_UNHANDLED) return result;
            handled |= result != 0;
            if (stop_first && handled) return true;
        }
    }
#define DISPATCH_AUTHORED_ABILITY(code_) do { \
        intptr_t const result = unit_dispatch_ability_code(ent, msg, payload, (code_), \
                                                             seen, &count, capacity, true); \
        if (msg == A_ISSUED_TARGET_ORDER && result != ABILITY_ORDER_UNHANDLED) return result; \
        handled |= result != 0; \
        if (stop_first && handled) return true; \
    } while (0)
    if (ent->data.UnitAbilities && ent->data.UnitAbilities->abilList) {
        PARSE_LIST(ent->data.UnitAbilities->abilList, token, parse_segment) {
            uint32_t code = 0;
            if (strlen(token) == 4) { memcpy(&code, token, 4); DISPATCH_AUTHORED_ABILITY(code); }
        }
    }
    if (msg == A_UNIT_REMOVE) {
        for (int32_t i = (int32_t)(ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0) - 1; i >= 0; i--)
            if (ent->unit_state->overrides.added[i]) DISPATCH_AUTHORED_ABILITY(ent->unit_state->overrides.added[i]);
    } else {
        FOR_LOOP(i, (ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0))
            if (ent->unit_state->overrides.added[i]) DISPATCH_AUTHORED_ABILITY(ent->unit_state->overrides.added[i]);
    }
    FOR_LOOP(i, ent->unit_state ? MAX_HERO_ABILITIES : 0)
        if (ent->unit_state->ranks[i].level && ent->unit_state->ranks[i].code)
            DISPATCH_AUTHORED_ABILITY(ent->unit_state->ranks[i].code);
#undef DISPATCH_AUTHORED_ABILITY
    return handled;
}

/* Engine-owned policies opt into generic lifecycle/order notifications on their registry row. */
static bool unit_dispatch_engine_event_abilities(edict_t *ent, abilityMsg_t msg, abilityCall_t const *call) {
    bool handled = false;
    FOR_LOOP(i, game.num_abilities) {
        ability_t const *ability = abilitylist + i;
        abilityitem_t item;
        abilityCall_t event_call;
        if (!(ability->flags & AB_ENGINE_EVENTS)) continue;
        item = MAKE(abilityitem_t, .code = strlen(ability->classname) == 4 ?
                    FS_SLKKey(ability->classname) : 0, .ability = ability);
        event_call = MAKE(abilityCall_t, .item = &item);
        if (call) event_call = *call;
        event_call.item = &item;
        handled |= S_AbilityMessage(ent, msg, &event_call) != 0;
    }
    return handled;
}

/* Unit-data abilities exist independently of command-card slots. Notifications visit every owner;
 * idle, acquisition, and ability queries stop when an owner consumes the decision. */
bool S_UnitAbilityEventWithCall(edict_t *ent, abilityMsg_t msg, abilityCall_t const *payload) {
    bool handled = false;

    if (!ent) return false;
    if (msg == A_AUTO_COMBAT_START || msg == A_AUTO_COMBAT_END || msg == A_UNIT_STAND || msg == A_DAMAGED)
        handled |= unit_dispatch_engine_event_abilities(ent, msg, payload);
    if (msg == A_DAMAGED) {
        if (ent->unit_state) {
            abilityCall_t status_call = payload ? *payload : MAKE(abilityCall_t, 0);
            status_call.status.slot = NULL;
            status_call.status.ability = 0;
            status_call.status.reason = STATUS_REMOVE_SCRIPT;
            FOR_LOOP(i, MAX_UNIT_STATUSES) {
                heroabilitystatus_t *status = ent->unit_state->statuses + i;
                abilityitem_t owner;
                abilityCall_t event_call;
                if (!status->level || !status->data) continue;
                owner = S_AbilityItem(status->source_ability ? status->source_ability : status->data);
                if (!owner.ability || !(owner.ability->flags & AB_STATUS_EVENTS)) continue;
                event_call = status_call;
                event_call.item = &owner;
                event_call.status.slot = status;
                event_call.status.ability = status->source_ability ? status->source_ability : status->data;
                S_AbilityMessage(ent, msg, &event_call);
            }
        }
    }
    if (msg == A_UNIT_INIT)
        return unit_dispatch_authored_abilities(ent, msg, payload, false, true, false) != 0;
    if (msg == A_MOVE_LEAVE || msg == A_DEATH || msg == A_UNIT_REMOVE)
        return unit_dispatch_authored_abilities(ent, msg, payload, false,
                                                 msg != A_DEATH, msg == A_MOVE_LEAVE) != 0;
    if (msg == A_NATURAL_MANA_REGEN_BLOCKED)
        return unit_dispatch_authored_abilities(ent, msg, payload, true, false, false) != 0;

    FOR_LOOP(i, num_innate) {
        abilityCall_t call = payload ? *payload : MAKE(abilityCall_t, 0);
        call.item = innate_items + i;
        handled |= S_AbilityMessage(ent, msg, &call) != 0;
        if (handled && (msg == A_IDLE || msg == A_NO_ACQUIRE || msg == A_NO_RETALIATE)) break;
    }
    return handled;
}

bool S_UnitAbilityEvent(edict_t *ent, abilityMsg_t msg) {
    return S_UnitAbilityEventWithCall(ent, msg, NULL);
}

void S_UnitAbilityMoveLeave(edict_t *ent, abilityProc_t next_move_proc) {
    abilityCall_t call = MAKE(abilityCall_t, .next_move_proc = next_move_proc);
    if (ent)
        unit_dispatch_authored_abilities(ent, A_MOVE_LEAVE, &call, false, true, true);
}

bool S_UnitAbilityMoveArrive(edict_t *ent) {
    return ent && unit_dispatch_authored_abilities(ent, A_MOVE_ARRIVE, NULL, true, false, false) != 0;
}

abilityOrderResult_t S_UnitIssuedTargetOrder(edict_t *issuer, cstring_t order, edict_t *target) {
    abilityCall_t call = MAKE(abilityCall_t, .entity = target, .order = order);
    if (!issuer || !order || !target || !target->inuse) return ABILITY_ORDER_UNHANDLED;
    return (abilityOrderResult_t)unit_dispatch_authored_abilities(
        issuer, A_ISSUED_TARGET_ORDER, &call, true, false, false);
}

/* Accepted instant/spell orders can leave the current movement object untouched.
 * Give registered policies and innate behavior owners a generic post-accept hook. */
bool S_UnitAbilityOrderAccepted(edict_t *ent, cstring_t order) {
    bool handled = false;
    abilityCall_t call = MAKE(abilityCall_t, .order = order);
    if (!ent || !order) return false;
    handled |= unit_dispatch_engine_event_abilities(ent, A_ORDER_ACCEPTED, &call);
    FOR_LOOP(i, num_innate) {
        abilityCall_t call = MAKE(abilityCall_t, .item = innate_items + i, .order = order);
        handled |= S_AbilityMessage(ent, A_ORDER_ACCEPTED, &call) != 0;
    }
    return handled;
}

/* Queued work is returned to the procedure that owns its order. The stored
 * order_id remains the concrete rawcode payload for that ability. */
bool S_UnitQueuedOrderEvent(edict_t *ent, unitOrder_t const *queued, abilityMsg_t msg) {
    ability_t const *ability;
    abilityitem_t item;
    abilityCall_t call;

    if (!ent || !queued || (msg != A_QUEUE_ORDER_START && msg != A_QUEUE_ORDER_CANCEL)) return false;
    ability = FindAbilityByOrder(queued->order);
    if (!ability || !ability->proc) return false;
    item = MAKE(abilityitem_t, .code = queued->order_id, .ability = ability);
    call = MAKE(abilityCall_t, .item = &item, .queued_order = queued);
    return S_AbilityMessage(ent, msg, &call) != 0;
}

static bool unit_target_ability_try(edict_t *target, edict_t *issuer, cstring_t order, uint32_t code,
                                    uint32_t *seen, uint32_t *seen_count, uint32_t seen_capacity) {
    abilityitem_t item;
    abilityCall_t call;
    if (!target || !issuer || !order || !code || !seen || !seen_count) return false;
    FOR_LOOP(i, *seen_count) if (seen[i] == code) return false;
    if (*seen_count < seen_capacity) seen[(*seen_count)++] = code;
    if (!G_UnitAbilityLevel(target, code)) return false;
    item = S_AbilityItem(code);
    if (!item.ability) return false;
    call = MAKE(abilityCall_t, .item = &item, .entity = issuer, .order = order);
    return S_AbilityMessage(target, A_TARGET_ORDER, &call) != 0;
}

/* Generic target-owned interaction dispatch. The target's concrete authored
 * rawcode is retained so derived AbilityData aliases can consume their own data. */
bool S_UnitTargetAbilityOrder(edict_t *target, edict_t *issuer, cstring_t order) {
    uint32_t seen[MAX_ABILITIES * 2 + MAX_HERO_ABILITIES] = {0};
    uint32_t seen_count = 0;
    uint32_t const seen_capacity = sizeof(seen) / sizeof(*seen);
    char const *abilities;

    if (!target || !target->inuse || !issuer || !order) return false;
    abilities = target->data.UnitAbilities ? target->data.UnitAbilities->abilList : NULL;
    if (abilities) {
        PARSE_LIST(abilities, token, parse_segment) {
            uint32_t code = 0;
            if (strlen(token) != 4) continue;
            memcpy(&code, token, 4);
            if (unit_target_ability_try(target, issuer, order, code, seen, &seen_count, seen_capacity))
                return true;
        }
    }
    FOR_LOOP(i, (target->unit_state ? ARRAY_COUNT(target->unit_state->overrides.added) : 0)) {
        uint32_t const code = target->unit_state->overrides.added[i];
        if (unit_target_ability_try(target, issuer, order, code, seen, &seen_count, seen_capacity))
            return true;
    }
    FOR_LOOP(i, target->unit_state ? MAX_HERO_ABILITIES : 0) {
        uint32_t const code = target->unit_state->ranks[i].level ? target->unit_state->ranks[i].code : 0;
        if (unit_target_ability_try(target, issuer, order, code, seen, &seen_count, seen_capacity))
            return true;
    }
    return false;
}

/* Dispatch projectile impact to the target's authored abilities before damage is applied. */
bool S_UnitProjectileHit(edict_t *projectile) {
    edict_t *target = projectile ? projectile->goalentity : NULL;
    if (!target || !target->inuse) return false;
    FOR_LOOP(i, game.num_abilities) {
        ability_t const *ability = abilitylist + i;
        abilityitem_t item;
        abilityCall_t call;
        uint32_t code;
        if (!ability->classname || strlen(ability->classname) != 4) continue;
        code = FS_SLKKey(ability->classname);
        if (!G_UnitAbilityLevel(target, code)) continue;
        item = MAKE(abilityitem_t, .code = code, .ability = ability);
        call = MAKE(abilityCall_t, .item = &item, .entity = projectile);
        if (S_AbilityMessage(target, A_PROJECTILE_HIT, &call)) return true;
    }
    return false;
}

ability_t const *FindAbilityByClassname(cstring_t classname) {
    FOR_LOOP(i, game.num_abilities) {
        if (!abilitylist[i].classname)
            continue;
        if (!strcmp(abilitylist[i].classname, classname))
            return abilitylist + i;
    }
    return NULL;
}

/* Command-card names use two namespaces. Engine commands (CmdBuild, CmdMove,
 * etc.) are full strings registered directly in abilitylist. WC3 abilities are
 * four-character rawcodes whose AbilityData alias may point at a base handler.
 * Only rawcodes belong in the SLK resolver: passing CmdBuild through FS_SLKKey
 * truncates it to CmdB and loses the registered build command. */
ability_t const *FindAbilityForCommand(cstring_t classname) {
    ability_t const *ability;

    if (!classname || !*classname) {
        return NULL;
    }
    if (strlen(classname) != 4) {
        return FindAbilityByClassname(classname);
    }
    /* Prefer a concrete rawcode registration before following AbilityData's
     * `code` alias. Some item abilities inherit a spell's data (for example
     * APrl/APrr from AHre) but have their own runtime class and pickup flags. */
    ability = FindAbilityByClassname(classname);
    if (ability) {
        return ability;
    }
    return FindAbilityByClassname(GetClassName(G_AbilityCodeName(classname)));
}

/* Keep the requested rawcode even when AbilityData resolves its code to a shared implementation. */
abilityitem_t S_AbilityItem(uint32_t code) {
    return MAKE(abilityitem_t, .code = code, .ability = code ? FindAbilityForCommand(GetClassName(code)) : NULL);
}

/* Dispatch is synchronous and retains the concrete row and authored rawcode in the typed payload. */
BZ_ABILITY_PROC(S_AbilityMessage) {
    ability_t const *ability = call && call->item ? call->item->ability : NULL;
    bool activating = msg == A_COMMAND || msg == A_ORDER || msg == A_VALIDATE || msg == A_EXECUTE ||
                      msg == A_AUTOCAST_ACQUIRE || (msg == A_AUTOCAST_SET && call && call->enabled);
    if (activating && ability && (ability->flags & (AB_COMMAND | AB_SPELL | AB_AUTOCAST | AB_ITEM))) {
        uint32_t const code = call && call->item ? call->item->code : 0;
        if (S_ManaFlareActive(ent) && code != MAKEFOURCC('A', 'm', 'f', 'l')) return false;
        if ((ability->flags & AB_SPELL) && code &&
            !G_UnitAbilityResearchAvailable(ent, code)) return false;
        /* Autocast acquisition runs independently of the normal cast pipeline.
         * Keep spell autocasts from repeatedly selecting targets while their
         * shared ability cooldown is active; non-spell autocasts (e.g. Repair)
         * do not have spell cooldowns and retain their own policy. */
        if (msg == A_AUTOCAST_ACQUIRE && (ability->flags & AB_SPELL) && code &&
            !S_SpellCooldownReady(ent, code)) return false;
        if ((code && !G_IsUnitAbilityAvailable(ent, code)) ||
            !S_AncientAbilityAvailable(ent, ability)) return false;
    }
    return ability && ability->proc ? ability->proc(ent, msg, call) : false;
}

bool S_UnitAbilityMessage(edict_t *ent, abilityMsg_t msg, abilityCall_t const *call) {
    uint32_t seen[MAX_ABILITIES * 2 + MAX_HERO_ABILITIES] = {0}, count = 0;
    if (!ent) return false;
    FOR_LOOP(i, num_innate) {
        abilityCall_t invoke = call ? *call : MAKE(abilityCall_t, 0);
        invoke.item = innate_items + i;
        if (S_AbilityMessage(ent, msg, &invoke)) return true;
    }
#define DISPATCH_UNIT_ABILITY(code_) do { \
        uint32_t const code = (code_); bool duplicate = false; \
        FOR_LOOP(k, count) if (seen[k] == code) { duplicate = true; break; } \
        if (code && !duplicate && count < sizeof(seen) / sizeof(seen[0])) { \
            seen[count++] = code; \
            char name[5] = {0}; memcpy(name, &code, 4); \
            if (G_ActorHasSkill(ent, name)) { \
                abilityitem_t item = S_AbilityItem(code); \
                if (item.ability) { \
                    abilityCall_t invoke = call ? *call : MAKE(abilityCall_t, 0); \
                    invoke.item = &item; \
                    if (S_AbilityMessage(ent, msg, &invoke)) return true; \
                } \
            } \
        } \
    } while (0)
    if (ent->data.UnitAbilities && ent->data.UnitAbilities->abilList) {
        PARSE_LIST(ent->data.UnitAbilities->abilList, token, parse_segment) {
            uint32_t token_code = 0;
            if (strlen(token) == 4) { memcpy(&token_code, token, 4); DISPATCH_UNIT_ABILITY(token_code); }
        }
    }
    FOR_LOOP(i, (ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0))
        if (ent->unit_state->overrides.added[i]) DISPATCH_UNIT_ABILITY(ent->unit_state->overrides.added[i]);
    FOR_LOOP(i, ent->unit_state ? MAX_HERO_ABILITIES : 0)
        if (ent->unit_state->ranks[i].level && ent->unit_state->ranks[i].code)
            DISPATCH_UNIT_ABILITY(ent->unit_state->ranks[i].code);
#undef DISPATCH_UNIT_ABILITY
    return false;
}

void S_EnableAbility(edict_t *ent, uint32_t code) {
    abilityitem_t item = S_AbilityItem(code);
    abilityCall_t call = MAKE(abilityCall_t, .item = &item);
    if (item.ability) S_AbilityMessage(ent, A_ENABLE, &call);
}

void S_DisableAbility(edict_t *ent, uint32_t code) {
    S_DisableGrantedAbility(ent, code, 1);
}

void S_DisableGrantedAbility(edict_t *ent, uint32_t code, uint32_t rank) {
    if (ent && ent->unit_state && ent->unit_state->autocast == code) G_SetUnitAutocast(ent, code, false);
    abilityitem_t item = S_AbilityItem(code);
    abilityCall_t call = MAKE(abilityCall_t, .item = &item);
    /* The grant slot has gone by now. Only the life-bonus procedure
     * needs its last rank; keep every other disable payload unchanged. */
    if (rank > 1 && item.ability && item.ability->proc == CAbilityMaxLifeBonus)
        call.level = rank;
    if (item.ability) S_AbilityMessage(ent, A_DISABLE, &call);
}

void S_RefreshAbilityLevel(edict_t *ent, ability_t const *ability) {
    abilityitem_t item = MAKE(abilityitem_t, .ability = ability);
    abilityCall_t query = MAKE(abilityCall_t, .item = &item);
    abilityCall_t changed;
    if (!ability || !ability->proc) return;
    changed = MAKE(abilityCall_t, .item = &item, .level = (uint32_t)S_AbilityMessage(ent, A_LEVEL, &query));
    S_AbilityMessage(ent, A_LEVEL_CHANGED, &changed);
}

/* The selected rawcode is shared state; each procedure owns its autocast policy and side effects. */
bool G_UnitAutocastIsOn(edict_t *ent, uint32_t code) {
    abilityitem_t item = S_AbilityItem(code);
    abilityCall_t call = MAKE(abilityCall_t, .item = &item);
    return ent && ent->unit_state && code && ent->unit_state->autocast == code && item.ability && (item.ability->flags & AB_AUTOCAST) &&
        G_UnitAbilityLevel(ent, code) && S_AbilityMessage(ent, A_AUTOCAST_ON, &call);
}

/* Keeping the alias through the UI and scheduler preserves authored cost, range and effect data. */
bool G_SetUnitAutocast(edict_t *ent, uint32_t code, bool enabled) {
    abilityitem_t item = S_AbilityItem(code), old;
    abilityCall_t call = MAKE(abilityCall_t, .item = &item, .enabled = enabled);
    if (!ent || !item.ability || !(item.ability->flags & AB_AUTOCAST) ||
        (enabled && !G_UnitAbilityLevel(ent, code))) return false;
    if (!enabled && !ent->unit_state) return true;
    G_InitUnitState(ent);
    old = S_AbilityItem(ent->unit_state->autocast);
    if (!enabled && old.code != code) return true;
    abilityCall_t prev = MAKE(abilityCall_t, .item = &old, .enabled = false);
    bool switched = enabled && old.code && old.code != code;
    /* Distinct procedures may share policy state (the two Repair families). Retire it before enabling the next. */
    if (switched) S_AbilityMessage(ent, A_AUTOCAST_SET, &prev);
    if (!S_AbilityMessage(ent, A_AUTOCAST_SET, &call)) {
        prev.enabled = true;
        if (switched) S_AbilityMessage(ent, A_AUTOCAST_SET, &prev);
        return false;
    }
    if (enabled) {
        ent->unit_state->autocast = code;
        ent->aiflags |= AI_AUTOCAST_ACTIVE;
    } else if (old.code == code) {
        ent->unit_state->autocast = 0;
        ent->aiflags &= ~AI_AUTOCAST_ACTIVE;
    }
    return true;
}

/* Dispatch the selected alias directly, including runtime-added abilities absent from UnitAbilities. */
bool G_TryUnitAutocast(edict_t *ent) {
    if (!ent || !(ent->aiflags & AI_AUTOCAST_ACTIVE)) return false;
    abilityitem_t item = S_AbilityItem(ent->unit_state->autocast);
    abilityCall_t call = MAKE(abilityCall_t, .item = &item);
    return G_UnitAutocastIsOn(ent, item.code) && S_AbilityMessage(ent, A_AUTOCAST_ACQUIRE, &call);
}

uint32_t FindAbilityIndex(cstring_t classname) {
    FOR_LOOP(i, game.num_abilities) {
        if (!abilitylist[i].classname)
            continue;
        if (!strcmp(abilitylist[i].classname, classname))
            return i;
    }
    return 255;
}

/* Shared casts and bespoke commands expose the same capability to HUD and item callers. */
bool S_AbilityHasCommand(ability_t const *ability) {
    return ability && ability->proc && (ability->flags & (AB_SPELL | AB_COMMAND));
}

/* The shared-cast bit owns dispatch; procedures can override command handling
 * and delegate the message to CAbilitySimpleSpell when it is not specialized. */
void S_AbilityCommand(edict_t *clent, ability_t const *ability) {
    abilityitem_t item;
    abilityCall_t call;

    if (!S_AbilityHasCommand(ability)) return;
    item = MAKE(abilityitem_t, .code = clent->client->menu.ability_code, .ability = ability);
    call = MAKE(abilityCall_t, .item = &item, .entity = clent);
    S_AbilityMessage(G_GetMainSelectedUnit(clent->client), A_COMMAND, &call);
}

void InitAbilities(void) {
    game.num_abilities = sizeof(abilitylist)/sizeof(abilitylist[0]);
    num_updates = 0;
    num_innate = 0;
    num_ability_index_procs = 0;
    FOR_LOOP(i, game.num_abilities) {
        ability_t *entry = &abilitylist[i];
        uint32_t n;
        abilityitem_t item = MAKE(abilityitem_t, .code = strlen(entry->classname) == 4 ? FS_SLKKey(entry->classname) : 0,
                                  .ability = entry);
        abilityCall_t call = MAKE(abilityCall_t, .item = &item);
        if (!entry->proc) gi.error("InitAbilities: %s has no procedure", entry->classname);
        entry->proc(NULL, A_INIT, &call);
        if (entry->flags & AB_INNATE) innate_items[num_innate++] = item;
        if (entry->flags & AB_UPDATE) {
            for (n = 0; n < num_updates && ability_updates[n] != entry->proc; n++) {}
            if (n == num_updates) ability_updates[num_updates++] = entry->proc;
        }
        for (n = 0; n < num_ability_index_procs && ability_index_procs[n] != entry->proc; n++) {}
        if (n == num_ability_index_procs) {
            ability_index_procs[num_ability_index_procs] = entry->proc;
            ability_index_values[num_ability_index_procs++] = i;
        }
    }
}

ability_t const *GetAbilityByIndex(uint32_t index) {
    if (index >= game.num_abilities)
        return NULL;
    return abilitylist + index;
}

uint32_t GetAbilityIndex(abilityProc_t proc) {
    if (!proc) return 255;
    FOR_LOOP(i, num_ability_index_procs)
        if (ability_index_procs[i] == proc) return ability_index_values[i];
    return 255;
}
