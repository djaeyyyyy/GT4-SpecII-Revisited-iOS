# Online scoreboard

Settings > Disc & saves > Online scoreboard (on by default; the game still asks before each upload, and Off stops it). After a race the game asks whether to upload the run's best
lap; the 20 fastest of each track are at https://gtmods.site/gt4-re-specii/leaderboards. Code: `src/gt4r/app/scoreboard.*`
(when to ask), `src/gt4r/net/time_upload.*` (the messages, the signature), `server/gt4r-directory` (the lobby directory, which
hands laps to the website), and in GT Mod Manager's repository `server/internal/api/specii_times.go` and
`server/internal/database/specii_times.go` (the checks and the board).

## Cars, stock and tuned

Only the disc's own cars go on the board: Spec II's, and the PSP cars patch's. Mod cars, the hybrids GT Mod Manager makes
(mod cars of their own) and any mod that changes cars' data or courses are left out, by the game and by the website (which
knows the disc's cars). Tuned cars are welcome and marked: the game compares the car as the race ran it with the car as sold
(`sim::stock_car`) and sends three bits, its setup (settings), its parts other than tires, and its tires (an Arcade race's
tire choice too); the driving aids and the wheels' look do not count. A player has a stock and a tuned entry for each track
and car, so a tuned lap never takes the place of a stock one; the board shows Stock or Tuned (what was changed on hovering)
and filters by it.

## What makes a time hard to make up

The game's source is public and runs on the player's computer, so nothing it sends can be proven true: a determined person can
change the game. These checks make a made-up time slow and difficult to send, and easy to catch.

| Check | Where | Stops |
|---|---|---|
| **No public way in.** The website takes times only from the lobby directory on its own machine, with a secret key. | website | posting to the website's API directly |
| **Return-routability cookie.** The directory answers only an address that proved it receives its replies. | directory | forged sender addresses, floods |
| **Race ticket.** At a run's start the game asks the directory for a ticket, signed by the server with the player, track and car. An upload needs its run's ticket: from the server, for that player, track and car, under a day old, used once. | directory, website | sending a time without running a race in the game, sending one race's time twice, a time on a track or car the race was not |
| **The race took as long as its laps.** The server's clock from the ticket to the upload must cover every lap claimed. | website | uploading a 1-minute lap a few seconds after starting |
| **The whole run.** Every lap of the run is sent; the best must be one of them and each a sane lap time (10 s to 1 h). | game, website | a best lap that is not one of the run's |
| **Official builds only.** Builds from GitHub Actions sign each upload with a key given by a repository secret (`GT4R_SCORES_SIGNING_KEY`, `cmake/scores_key.cmake`); the website checks it (`SPECII_BUILD_KEYS`, several allowed so a leaked key can be retired). Other builds do not offer uploads. | game, website | scripts and builds of one's own |
| **Speed limits.** From each track's length (read from the disc): an average above 480 km/h is refused; above 340 km/h held. | website | impossible times |
| **Record jumps held.** A time more than 2 % under the track's record is held. | website | a made-up time that is merely plausible taking the top spot unseen |
| **Review queue.** Held times show nowhere until an administrator approves them; they see the run's laps and how long the race took, and can approve, reject or ban. | website | the above, by a person |
| **Spec II discs and cars.** Any Spec II image the game starts (made from the USA or the Japan / South Korea Online Beta, with or without the PSP cars patch; the disc's fingerprint is kept with the time), its own tracks and cars; no mod that changes cars' data or courses; no B-spec, no computer-driven laps, no license tests or missions. | game, website | laps from modified games |
| **Bans and limits.** Administrators remove times and ban a game (its random id) under any name; 20 uploads and 20 tickets a minute per address. | website, directory | repeat offenders, floods |

## What it does not stop

- **Someone who takes the key out of an official build** (it is scrambled, not hidden: a program has to be able to read its
  own key) and waits out each race in real time can still send a plausible time. The speed checks, the record hold and the
  review queue are what catch that. A key known to leak is retired by building with a new secret and removing the old key
  from `SPECII_BUILD_KEYS`.
- **A modified game** that really drives (a stronger car than the data says, or a slower clock) produces laps that pass every
  check. Only checking a replay of the lap would catch that.
- **Names are not accounts**: anyone may upload under another's name.

A replay check (the game uploads its replay of the best lap, which the website keeps for anyone to watch, or replays itself)
is the step that would close most of these.
