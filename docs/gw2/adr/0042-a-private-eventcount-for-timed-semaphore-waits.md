# A private eventcount for timed waits on a local semaphore

Decided 2026-12-27. Status: accepted.

With `WINE_HEAT_WAKE=skip` (ADR 0018) a release makes a wake call for as long as `heat_waiters` counts a
sleeper, and a woken thread leaves that count only once it runs. A thread that releases a semaphore
often enters the kernel for nothing on every release in between. `WINE_HEAT_SEM_ONE_SPIN` doesn't help
a wait with a timeout, since it takes infinite waits only.

So `WINE_HEAT_WAKE=eventcount` gives each msync slot a word private to the process. A waiter sets its
lowest bit, looks at the semaphore's count once more and sleeps on the word. The first release that sees
the bit claims it and wakes, and the releases after it make no call. `heatevc.h` has the rules and why no
wake is lost. The mode turns `skip` on, which decides about the sleepers on the shared word.

- **It takes one kind of wait**: one object, not alertable, a finite timeout, msync's reference count at
  most 2. An infinite wait stays on the shared word, so a thread that idles for good isn't woken by the
  limit below.
- **The word counts its claims.** A plain flag loses a wake with two waiters: the second one sets it
  again before the first one's compare in the kernel.
- **A release looks at the word whatever the reference count is**, and so does a wait-all's put-back.
- **No private sleep is longer than 100 ms.** The reference count has another process only from its first
  use of the semaphore. If that comes while a thread sleeps privately, that process's release can't wake
  it. The wait looks again after 100 ms at most, and by then the count sends it to the shared word.

## Consequences

- Off by default. No process gets it without the word in `WINE_HEAT_WAKE` and its name in
  `WINE_HEAT_EXE`.
- A thread in a timed wait on a quiet semaphore wakes ten times a second.
- After a timeout the bit stays set, so the next release can make one wake call that finds nobody.
- `evc_wake` counts the calls on the private word. `wake_none` has the empty ones of both words.

## Alternatives I rejected

- **A 0 and 1 flag**, for the lost wake above.
- **Sleeping for the whole timeout.** A wait of minutes could then miss another process's release for as
  long.
- **A spin on timed waits.** It takes a core's time from the thread that waits, and the claim alone gets
  the calls down to one for each sleep.
