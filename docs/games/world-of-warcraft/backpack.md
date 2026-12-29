# Backpack

The server owns sixteen inventory slots. Open the backpack and select a slot to see its name. Weapons, shields and armor offer [Equip](equipment.md). Other items offer Use and Split. Select another slot to move, merge matching known item IDs up to their catalog stack limit, or swap different items. Split selects half the stack (rounded down) for an empty destination. Closing the window clears selection.

The server accepts `bag_use <slot>`, `bag_move <from> <to>` and `bag_split <from> <to>` with zero-based slot numbers. It validates indices, contents and counts. [Minor Healing Potion and Tough Jerky](consumables.md) provide immediate healing on a cooldown and interruptible healing over time respectively. All eight [bandages](crafting.md#first-aid) provide interruptible healing over time. Use a Light Armor Kit to add eight armor to an intact chest piece.

Known loot and consumables carry stable item entries and explicit stack limits. Insertion fills partial stacks before empty slots and is transactional. If the whole item quantity cannot fit, no slot changes. Unknown IDs and legacy presentation-only items are kept as separate stacks and never merged by name or icon. Loot uses the same insertion routine as merchant transactions.

Gear keeps its [durability](weapon-rules.md) through swaps, bank transfers, sale and buyback.
