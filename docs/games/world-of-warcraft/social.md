# Social commands

Open **Social** to view the active character's contacts, page through them and remove names. The game runs one local character at a time. Friends and ignored names are personal lists. The game has no remote chat delivery, presence service or online friend requests. AFK and DND last for the current session. Rolls go to the issuing player's console.

| Console command | Behavior |
| --- | --- |
| `cmd social list` | Print contacts, notes and current status. |
| `cmd social add friend Mira "First Aid"` | Add a friend with an optional note. |
| `cmd social add ignore Nilo` | Add a name to the ignore list. |
| `cmd social remove Mira` | Remove either kind of contact. |
| `cmd social note Mira "Meet at the bridge"` | Change a friend's note. |
| `cmd social status afk "Dinner"` | Set an optional away message. |
| `cmd social status dnd` | Set Do Not Disturb. |
| `cmd social status back` | Clear the status and message. |
| `cmd social roll`, `cmd social roll 3 12` | Roll from 1 to 100 or use custom inclusive bounds between 1 and 10,000. |

The [character save](character-progress.md) holds up to twelve names, each on one list. Names must be unique ignoring case and differ from the current character's name. Contact names have 31 bytes available, notes and status messages 63 bytes. Each field must terminate within its storage and contain no control characters.

WoWee added [contact management and dice rolls](https://github.com/Kelsidavis/WoWee/commit/6f45c6ab6913e53527e1a036e847170dd674b619) and then [away and busy status](https://github.com/Kelsidavis/WoWee/commit/41844ecc6915adf8d4a4878559a9a1cf6716bd41). Run `make test-wow-game test-wow-menu test-wow-engine` to check player identity, list validation, saves and roll replies.
