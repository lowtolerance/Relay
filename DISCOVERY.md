# Finding a board in Relay

The discovery catalog ships with 14 connection choices for 13 boards. You can browse offline. Looking at a listing or searching the catalog sends no traffic to a board, and it leaves your saved directory unchanged. A listing describes a published address. The board may be unavailable or have moved.

## Search

Press **/** on Boards and type part of a name, address, port, group, feature, or protocol. Every word must appear somewhere in the same entry. Search ignores ASCII case, and words can appear in any order.

| Try | What to look for |
| --- | --- |
| `nightline ssh` | The TAF profile with automatic graphics negotiation |
| `doors synchronet` | Boards that publish classic door software or host games |
| `vintage c64` | A Commodore board with a 40-column profile |
| `atari 8000` | The Atari board on port 8000 |
| `windows rip` | The Windows Source and its graphical menus |
| `chat ssh` | A board with chat available over SSH |

Favorites come first in the default listing. A saved route keeps its label, account, group, profile and screen size. Search also recognizes its original public title and category. If you have multiple accounts on one route, they stay separate. The public catalog contains no account names. Relay excludes the saved username field from discovery search.

**Before connecting**, check the address, protocol and selected account. Supply your own username for SSH and compare a new host key with the operator's fingerprint. Telnet sends plaintext. Avoid passwords and private messages on those connections. Review [connection settings](CONNECTIONS.md) for port and terminal details. Use the [board directory](DIRECTORY.md) to save personal settings.

## Catalog references

The starter routes for Nightline, Vertrauen and The Windows Source come from [Relay-Examples.lst](Relay-Examples.lst) and earlier Relay call tests. The remaining addresses come from public operator pages or board listings. The links below document the choices as of December 30, 2026. They are references for the reader and are never fetched by Relay.

| Board and reference | Host | Connection | Initial display |
| --- | --- | --- | --- |
| [Nightline](https://nightlinebbs.com/) | nightlinebbs.com | SSH 22 | TAF Auto, fit window |
| [Nightline](https://nightlinebbs.com/) | nightlinebbs.com | Telnet 23 | ANSI 80 × 25 |
| [Vertrauen](https://vert.synchro.net/) | vert.synchro.net | Telnet 23 | ANSI 80 × 25 |
| [The Windows Source BBS](https://8bitboyz.com/bbs-listing/the-windows-source-bbs/) | bbs.windowssourcebbs.com | Telnet 2323 | ANSI 80 × 25 |
| [Digital Distortion](https://www.telnetbbsguide.com/bbs/digital-distortion/) | bbs.digitaldistortionbbs.com | SSH 22 | ANSI 80 × 25 |
| [The Fool's Quarter](https://foolsquarter.com/bbs/files.html) | fqbbs.synchro.net | SSH 2022 | ANSI 80 × 25 |
| [Cyrellia BBS](https://www.cyrellia.com/) | bbs.cyrellia.com | SSH 2222 | ANSI 80 × 25 |
| [InterLinked BBS](https://bbs.phreaknet.org/) | bbs.phreaknet.org | SSH 22 | ANSI 80 × 25 |
| [8-Bit Boyz BBS](https://8bitboyz.com/bbs-listing/8-bit-boyz-bbs/) | bbs.8bitboyz.com | Telnet 6502 | ANSI 80 × 25 |
| [Level 29](https://bbs.retrobattlestations.com/) | bbs.fozztexx.com | Telnet 23 | ANSI 80 × 25 |
| [Particles!](https://www.particles.org/particlesbbs/sample-page/) | particlesbbs.dyndns.org | Telnet 6400 | PETSCII 40 × 25 |
| [Part-Time BBS](https://8bitboyz.com/bbs-listing/part-time-bbs/) | ptbbs.ddns.net | Telnet 8000 | ATASCII 40 × 24 |
| [Aerodrome](https://www.telnetbbsguide.com/bbs/aerodrome/) | theaerodromebbs.com | Telnet 6502 | ANSI 80 × 25 |
| [AfterHours BBS](https://web2.thekeep.net/wp/retro-bbs/) | thekeep.net | Telnet 9918 | ANSI 80 × 25 |

The Windows Source listing mentions port 23. Relay keeps 2323 because that port worked in the project's previous Windows tests. Its default is ANSI. Choose RIP in the directory to try graphical menus. [Particles! also supports 80-column ANSI](https://www.particles.org/particlesbbs/how-to-connect/).
