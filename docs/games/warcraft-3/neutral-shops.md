# Warcraft III Neutral Shops And Mercenary Camps

## Contract

OpenRealm's neutral-shop path is data-driven from unit/item tables rather than shop-specific rawcodes. A live unit with a non-empty
`UnitProfile.sellItems` (`Sellitems` / `usei`) or `UnitProfile.makeItems` (`Makeitems` / `umki`) is an item shop; a live unit with a non-empty `UnitProfile.sellUnits` (`Sellunits` /
`useu`) is a unit shop. Neutral Passive shops are public; owned/racial shops require ordinary `G_UnitCanControl()` authority. Enemy
shops are not made usable merely because they carry merchandise, and allied `Aall` sharing remains explicit future policy. A Neutral
Passive shop remains a neutral world selection: this does **not** grant the selecting player ordinary `G_UnitCanControl()` authority
over the building.

The supported purchase flows are:

```text
selected neutral item shop
    -> resolve nearby inventory patron for local player
    -> build item buttons from Sellitems
    -> validate stock/resources/inventory
    -> SP_SpawnAtLocation(item)
    -> G_PickupItem(patron, item)

selected neutral unit shop
    -> resolve nearby Aneu-eligible patron for local player
    -> build unit buttons from Sellunits, including Tavern Heroes
    -> validate stock/resources/food
    -> SP_SpawnAtLocationNoBirth(unit)
    -> find deterministic legal building exit
    -> activate food for the purchasing player
```

`Sellunits` support in this path intentionally excludes Heroes. Taverns share the same object-data field but require separate Hero
availability, tier/limit, and neutral-Hero purchase rules; treating those as ordinary mercenaries would be incorrect.

Pawn/sell-back reuses inventory drag target mode. Dropping a pawnable carried item on an item shop while within the authored
`GiveItemRange` removes the item and refunds the local player using `Misc.PawnItemRate`.

## Data Flow

| Behavior | Source |
| --- | --- |
| Item merchandise list | `UnitProfile.sellItems` (`Sellitems` / `usei`) and `UnitProfile.makeItems` (`Makeitems` / `umki`) |
| Unit merchandise list | `UnitProfile.sellUnits` (`Sellunits` / `useu`), including Tavern Heroes |
| Shop item-slot capacity | `SetAllItemTypeSlots` / `SetItemTypeSlots`, stored in `edict.stock.item_slots` |
| Shop unit-slot capacity | `SetAllUnitTypeSlots` / `SetUnitTypeSlots`, stored in `edict.stock.unit_slots` |
| Item gold/lumber price | `ItemData.goldcost`, `ItemData.lumbercost` |
| Unit gold/lumber/food price | `UnitBalance.goldCost`, `lumberCost`, `foodUsed` |
| Item maximum / replenish / start | `ItemData.stockMax`, `stockRegen`, `stockStart` |
| Unit maximum / replenish / start | `UnitBalance.stockMax`, `stockRegen`, `stockStart` |
| Pawn permission | `Apit` marker on the shop plus `ItemData.pawnable` |
| Pawn refund factor | `Misc.PawnItemRate` |
| Item handoff range | `Misc.GiveItemRange` |
| Neutral-shop activation range | Aneu/Aall `DataA`; 450 world-unit fallback for minimal/custom data |

A zero `stockStart` begins at `stockMax`. A positive start delay begins at zero stock; the first copy becomes available when the delay
expires, and further copies replenish every `stockRegen` until `stockMax`. Item and unit runtime stock are separate arrays on the shop
edict and are shared between players, so one player's purchase changes what every player sees.

Unit merchandise balance values resolve through the map-local `war3map.w3u` `UnitBalance` overlay before stock is initialized. This
includes `usma` (Stock Maximum), `usrg` (Stock Replenish Interval), `usst` (Stock Start Delay), and ordinary balance fields such as
unit cost/food when the map modifies them. Original-unit edits are also the inheritance source for custom unit IDs.

Item merchandise values use the matching map-local `war3map.w3t` `ItemData` overlay. `isto` (Stock Maximum), `istr` (Stock
Replenish Interval), `isst` (Stock Start Delay), price/model and other registered ItemData fields therefore override the base SLK row
before merchant stock is initialized. Original-item edits are the inheritance source for custom item IDs.

Stock updates are lazy: command-card queries and purchase attempts advance expired timers. No per-frame shop thinker is needed. The
stock fields are inline numeric `edict_t` state and are represented by `stock_fields` in `g_save.c`; save format 29 preserves item and
unit counts, each entry's effective maximum, plus absolute restock deadlines, while `level.stock` preserves the global item/unit slot
defaults. No `F_EDICT` pointer fixups are required.

## Profile units and scripted additions

A shop has one persisted unit-stock list, but the unit-type slot budget for
script additions does not consume the profile's hard-coded `Sellunits`.
Compare rawcodes, not indices: a script may remove and re-add a profile type.
A zero slot budget still prevents insertion. The shared storage cap and item
stock paths are unchanged. A buyer's zero tech allowance hides that unit from
their card and blocks a direct purchase, not another player's stock. This is
distinct from depleted stock, insufficient resources or a positive limit.

Tests: `wc3_items.dynamic_unit_stock_does_not_lose_slots_to_profile_buttons`,
`wc3_items.dynamic_unit_stock_excludes_unavailable_types_per_buyer`.

## Patron Selection

Warsmash's `CAbilityNeutralBuilding` retains one selected interaction unit per player and periodically reacquires it. OpenRealm's
current implementation resolves the patron deterministically when UI/purchase state is requested and attaches the authored Aneu target
arrow above the focused shop's eligible patron. The effect is removed or retargeted when the focused shop/patron changes. It reads Aneu/Aall `DataA` for
activation radius and `DataB` for the authored interaction type (inventory unit, non-building, or any unit), then chooses the nearest
eligible living **unit the local player can control**, including units with explicit shared-control authority, with entity number as a stable tie-break. Item shops without Aneu/Aall preserve their older
inventory-carrier rule; `Sellunits` has no safe interaction fallback and therefore requires valid Aneu/Aall `DataB` data.

Item purchase still requires inventory capacity even when Aneu is more permissive. Unit purchase does not incorrectly require an
inventory. The selected item shop's inventory panel borrows the resolved inventory patron's display while the shop remains the selected
world entity. OpenRealm still resolves patrons on demand rather than persisting Warsmash's explicit per-player selected patron.

## Command Card And Purchase

`Get_Commands_f()` has a narrow neutral-shop exception to its normal control gate. `G_GetShopButtons()` combines authored `Sellitems`
and `Makeitems` plus supported `Sellunits` entries into the 12-slot command card. Item art/text/cost formatting continues to use ItemFunc/ItemStrings
and `ItemData`; unit art/text/cost formatting reuses the normal unit command-button path and `UnitBalance`.

When a controlled unit is also a vendor, reserve the displayed unit command positions before placing
stock in the remaining cells in row order. Disabled merchandise still occupies a cell; it must not hide
Move or Stop. This combines the existing lists within the same 12-button budget, not a new input mode.

Within a unit-sale callback, a script may remove the sold unit and read its name from a saved unit
handle before returning. This exception to pending-removal filtering is limited to the current
`GetSoldUnit()` identity and generation, not other removed units, other handle kinds, a later event or
a persisted handle. Removal still hides the unit immediately. See `wc3_items.mobile_shop_*`.

A shop button click is handled before the ordinary `G_UnitCanControl()` check. The authoritative path first verifies that the selected
shop actually carries the raw object ID, then dispatches to item or unit purchase. Item purchase revalidates patron, stock, inventory
space, gold and lumber. Unit purchase revalidates patron, stock, gold, lumber and food before spawning anything.

Merchandise uses the unit profile's `Sellitems` and `Makeitems` lists, including bot shopping. Each item's `ItemFunc.txt` `Requires` list is checked when building its button, when selecting bot purchases, and again at purchase. A requirement category with `DependencyOr` is satisfied when any listed unit type is present; for example, retail `phea` requires `TWN2`, whose `ItemFunc.txt` `DependencyOr` lists `hkee`, `ostr`, `etoa`, and `unp1`. Moonstone and Lesser Clarity Potion have no such requirement and remain available without a Tree of Ages. Malformed requirement entries are logged and fail closed. These checks are independent from `stockStart`/`stockRegen`: unlocking a tier does not recreate or reset the shop's stock state.

Map-created item stock IDs inherit command-button art lookup from the item ID they were based on. The button command retains the map-created ID so JASS sale triggers can still distinguish the offered choice.

A successful mercenary or Tavern Hero hire is immediate rather than a training queue. The new unit is created directly for the
purchasing player without a Birth presentation, moved to the same deterministic legal producer-exit search used by trained units,
then has food activated. Tavern Heroes receive normal level-one Hero progression and a runtime name selected from their authored
`Propernames` list, using the same selector as altar-trained Heroes. Gold/lumber and shared stock are deducted only after
spawn/placement succeeds. Before spawn, Tavern Hero admission uses the same authored `Requires`, `Requires1`/`Requires2` hall-tier
checks and player-wide three-Hero limit as Altar recruitment. `DependencyOr` aliases such as `TALT`, `TWN2`, and `TWN3` resolve
against the player's completed race buildings. Locked Tavern Heroes remain visible but disabled, and the purchase path rechecks
eligibility. Failures leave resources and stock unchanged. Hero hires do not increment mercenary-hired score.

## JASS Stock Overrides

Warcraft campaign scripts can override neutral item and unit stock at runtime. OpenRealm registers `AddItemToStock`,
`AddItemToAllStock`, `RemoveItemFromStock`, `RemoveItemFromAllStock`, and the corresponding four unit-stock natives. Add natives use
their explicit `currentStock` and `stockMax` immediately, intentionally bypassing an authored `stockStart` delay for that runtime
entry. If current stock is below the supplied maximum, the item's or unit's authored `stockRegen` controls later replenishment.

Per-shop item forms require Warcraft `Asid` (Sell Items Dynamic); unit forms require `Asud` (Sell Units Dynamic). The all-shop forms
apply to currently live sellers carrying the corresponding ability. Runtime-added item/unit types participate in the same shared
command-card, purchase, save/load, and replenishment paths as authored merchandise. Removing stock removes only the merchandise entry;
it does not affect items already purchased or mercenaries already hired. `SetAllItemTypeSlots` / `SetItemTypeSlots` and their unit
counterparts still bound how many runtime entries each shop can carry.

## Pawn / Sell Back

`ItemDrag` already owns right-click inventory drag target mode. Its entity callback now recognizes neutral item shops. A sale succeeds
only when:

- the dragged item is still carried by a local-player-controlled inventory unit;
- the target shop carries the `Apit` purchase-item marker ability;
- `ItemData.pawnable` is true;
- carrier and shop are within `Misc.GiveItemRange` plus collision radii.

The refund is `ceil(authored cost * PawnItemRate)` independently for gold and lumber, matching the Warsmash behavior. The removed item
is not inserted into the shop's authored merchandise or stock.

## Known Gaps

- `Aall` shop-sharing/allied-building policy is not implemented.
- OpenRealm bounds patron reacquisition to the selected-shop refresh (every 150 ms), rather than running independent
  Aneu acquisition on all neutral shops when the UI is closed.
- Walking an out-of-range Hero to the shop before pawning is not implemented; pawn targeting succeeds only when already in range.
- Shared hero availability across separate Taverns and retail-specific duplicate-hero restrictions beyond the configured per-type limits still need validation.
- Power-up/auto-use-on-acquire item semantics remain part of the broader item lifecycle and are not special-cased by the shop.
- Item `Requires` / `DependencyOr` processing currently uses completed unit-type counts; other requirement categories and amount semantics need separate evidence before expanding the contract.

## Verification

`games/warcraft-3/game/tests/t_items.c` covers:

- nearby inventory-unit item-shop patron resolution;
- item purchase cost deduction and authoritative inventory handoff;
- Ancient of Wonders `Makeitems` merchandise, ItemFunc `Requires` / `DependencyOr` button gating, and authoritative locked-purchase rejection;
- malformed requirement rejection;
- out-of-range item purchase rejection with unchanged resources;
- shared item stock exhaustion and `stockRegen` replenishment;
- runtime `AddItemToStock` current/max overrides, replenishment, removal, and all-shop native registration;
- map-local `war3map.w3t` ItemData stock overrides and custom-item inheritance;
- non-inventory mercenary patron resolution;
- immediate mercenary ownership, resource deduction, and food activation;
- Tavern Hero stock inclusion, tier and three-Hero admission, per-type hero maximum, unit-sale JASS context, disabled requirement presentation, instant Hero spawn/progression and proper-name selection, resource/food deduction, and exclusion from mercenary score;
- unit `stockStart` / `stockRegen` / `stockMax` command availability;
- runtime `AddUnitToStock` current/max overrides, replenishment, removal, and all-shop native registration;
- map-local `war3map.w3u` UnitBalance stock overrides and custom-unit inheritance;
- failed mercenary food validation preserving stock/resources;
- pawnable item removal and `PawnItemRate` refund.

`games/warcraft-3/game/tests/t_bot.c` also verifies that Hero item policy buys unlocked merchandise from `Makeitems` and skips a
higher-priority item whose `Requires` gate is unsatisfied. `games/warcraft-3/game/tests/t_game.c` additionally round-trips both item and
unit shop stock/timer state through the save schema. The
test fixture's `spro`, `moon`, `plcl`, `phea`, `oven`, and `nmer` rows carry explicit price/food/stock metadata; its `phea` ItemFunc row requires `TWN2`, with the retail four-race `TWN2.DependencyOr` list in ItemFunc. The focused gameplay suite is
`+dedicated 1 +test 'wc3_items.*'`; save changes must also run the save tests and the full suite required by `CONTRIBUTING.md`.

## Merge hardening (November 2026)

Neutral patron arrows use the existing `SVF_OWNER_ONLY` snapshot gate, with `s.player` set to the viewer; their target refresh is bounded at 150 ms while the shop is selected. Tavern recruitment checks per-type `SetPlayerTechMaxAllowed` limits as well as hero-tier prerequisites. Successful unit sales publish both unit and player-unit sale events, with the new unit captured per queued event for `GetSoldUnit()` rather than using a mutable global.
