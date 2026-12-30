/* Retail glue lives in Core. Keep the data and localized overlays in VFS
 * order so GameData, LocalizedData and Assets use the same paths as MPQs. */
#define CASC_MOUNT_PREFIXES \
    "mods/core.sc2mod/base.sc2data", \
    "mods/core.sc2mod/base.sc2assets", \
    "mods/core.sc2mod/enus.sc2data", \
    "mods/core.sc2mod/enus.sc2assets", \
    "mods/liberty.sc2mod/base.sc2data", \
    "mods/liberty.sc2mod/base.sc2assets", \
    "mods/liberty.sc2mod/enus.sc2data", \
    "mods/liberty.sc2mod/enus.sc2assets"
