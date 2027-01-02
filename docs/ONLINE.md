# Online races

Up to 8 people in one race, each on their own PC with their own full picture. Up to 4 of them can share a PC (split screen).

## Host and join

1. One player picks **Race! > Multiplayer Race > Online > Host a Race** and a car. The top left shows the addresses others can join at.
2. The others pick **Online > Join a Race**. Races on the same home network are listed. Otherwise choose **Address**, type the host's, and
   **Join this address**.
3. The host picks the track, direction, laps, number of cars and pick-ups, then **Start the Race** once everybody has a car. The
   computer drives the cars that are left.
4. After the race everyone is back in the lobby for the next one.

**Your name** is what the others see above your car. **Players on this PC** is how many of you sit at this one.

## What you need

- The same version of the game. The discs may differ: a USA and a Europe disc can race each other.
- The host's PC must be reachable: on the same home network, on a virtual network (Hamachi, ZeroTier, Tailscale and the like), or over the
  internet with UDP port 5510 forwarded to it in the router. Only the host needs that.
- Windows asks once whether the game may use the network. Allow it, at least for private networks.

The host sees the address of everyone who joins, and they see the host's. Play with people you know.

## In the race

- The pause menu opens over the race, which goes on. There is no Restart.
- Who leaves, or loses the connection, is replaced by the computer. When the host leaves the race ends for everybody.
- A press is used a moment later than offline, by the time it takes to reach everyone: 2 ticks (33 ms) on a home network, more the
  further away the players are.
- "Waiting for ..." means that player's PC or connection is behind.
- Tracks from the Track Editor and championships are not offered online.
