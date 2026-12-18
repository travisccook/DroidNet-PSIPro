# A switch that makes the PSI confirm every command (ESP32 build)

Approved by the owner on 2026-12-18 ("go for it"). A small change.

## Why

Testing over the mesh shows only that a command was delivered: the WCB logs a node that does not acknowledge it. What
the PSI then did with it is invisible, because the JawaLite parser drops a bad command, and one for the other PSI,
without a word. The owner wants to see, while testing, that each command was received and run. The first use: finding
why some Comlink commands seemed to need a second try (2026-12-17).

## Goals, non-goals

- Goal: on request, each board answers every command it takes with what it did, and how long the command waited in its
  queue.
- Goal: a status query at any time: the mode it shows, the brightness, and counts since the start.
- Non-goal: changing what any command does. Non-goal: the Pro Micro build; its images stay byte-identical
  (test/host/avr_baseline.sha256).
- Anti-goal: a switch left on by mistake that fills the mesh. It is never saved, and it turns itself off.

## Approaches

1. **(chosen)** Answers to the WCB that sent each command, switched on and off over the mesh. They go out of that WCB's
   USB port like #PSI's, so they land in the Signal Booster's log beside the command that caused them.
2. A status query only, with counters. No traffic per command, but it says nothing about which command did what, or
   when.
3. A log on the board's own USB port. No use with the board in the droid.

## Design

- `#PSL1` turns it on, `#PSL0` off, `#PSL` asks; the answer is `#PS:TRACE on` (with the minutes left) or
  `#PS:TRACE off`. On the USB console: `trace on`, `trace off`, `trace`. Held in memory only, so a restart turns it
  off, and it turns itself off after 30 minutes.
- While on, after each command a board takes from the mesh or the console (not the #PS ones, which answer anyway), it
  answers the sender: `#PS:ACK <command> <outcome> q=<ms>`. The outcome is `ran`; `other` (a T for the other PSI);
  `held` (a D the contract layer kept off its show); `bad` (the parser refused it); or `contract` (a `!` line, which
  the contract layer handles and answers itself). The command is cut at 40 characters. q is the time from its arrival
  on the radio to its run; 0 for the console.
- `#PSS`, any time: `#PS:STAT mode=<n> bright=<n> rx=<n> ran=<n> other=<n> held=<n> bad=<n> contract=<n>
  dropped=<n> trace=on|off`.
- The parser records its outcome through a macro that is empty in the Pro Micro build.
- The line queue keeps each line's arrival time.

## Left to the builder

The names, where the counters live, and the tests, as the host suite already does it for #PSI.
