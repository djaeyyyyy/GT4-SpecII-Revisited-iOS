# GT4 SpecII Revisited lobby directory

This service supplies public internet-lobby discovery to the game and a read-only JSON API to a website. It uses only the
Python standard library. The game advertises lobbies hosted through a relay; the directory is not the game relay and never
participates in game traffic. Session codes still go through the existing relay lookup and game-version checks.

## Run

```sh
GT4R_DIRECTORY_PORT=47632 GT4R_API_HOST=127.0.0.1 GT4R_API_PORT=8765 \
GT4R_API_ORIGIN=https://gtmods.site python3 gt4r_directory.py
```

Open UDP port **47632** for game clients. Keep TCP **8765** bound to localhost and put it behind the website's TLS reverse
proxy. The included `gt4r-directory.service`, `nginx-location.conf`, and `Caddyfile.snippet` are deployment examples. The service expires lobbies
without a heartbeat after 20 seconds, limits packet rates and table size, and checks return-routability cookies before
accepting state-changing requests. It keeps data in memory only. Player display names and track/lobby metadata are public
because the game browser and website API expose them.

The app can point its UDP directory client at a different hostname using `GT4R_DIRECTORY_HOST`; by default it uses
`gtmods.site`. The relay and directory are separate ports: relay UDP **47631**, directory UDP **47632**.

## Website API

The sample Nginx mapping exposes these at `https://gtmods.site/specii/api/v1/...`:

* `GET /stats` — `game`, `lobby_count`, and `player_count`.
* `GET /lobbies` — summary plus lobby records containing relay, session code, lobby/host name, disc id, track label and
  display name, player names/count, current player position and lap during races, player limit, and whether the lobby is racing.
  Each record also has a `join_link` (`gt4specii://join/...`) for browsers where the game URI scheme is registered.

Both endpoints accept optional `relay`, `disc`, `offset`, and `limit` query parameters. `limit` is capped at eight. Replies
are JSON with `Cache-Control: no-store`. For example:

```sh
curl 'https://gtmods.site/specii/api/v1/lobbies?disc=gt4'
```

Do not proxy the API to the public website until the directory service is installed and the Nginx locations are enabled.

## Best laps

The game's online scoreboard sends a best lap here too (message 8, answered by 9), behind the same return-routability
cookie. The directory keeps nothing of it: it posts the time to the website's server on the same machine
(`GT4R_SCORES_URL`, by default `http://127.0.0.1:8090/api/v1/specii/times`) and sends the answer back. Both need the same
secret, `GT4R_SCORES_KEY` here (`/etc/gt4r-directory.env`) and `SPECII_SCORES_KEY` there; without it every time is answered
"not available now". Twenty times a minute are taken from one address. The traffic is not encrypted, so it carries no account
and no password: players are told apart by their Online battle name,
and a random number the game makes at its first upload lets the website refuse a banned game under any name.

`python3 -m unittest discover server/gt4r-directory` runs its tests.
