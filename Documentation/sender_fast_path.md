# AF_CONN sender fast path

This fork carries an opt-in, benchmarkable fast path for the libkvswebrtc
DataChannel sender. The target is one AF_CONN SCTP association carrying several
DataChannels over DTLS. It does not change SCTP, DCEP, DTLS, or browser-visible
DataChannel semantics.

## Why this is not a general "zero-copy SCTP" patch

The sender has three different ownership domains:

```text
application message
  -> SCTP-owned chunks kept for retransmission
  -> temporary SCTP packet mbuf chain
  -> contiguous DTLS plaintext passed to SSL_write()
  -> encrypted UDP datagram
```

SCTP must retain DATA until it is acknowledged, and the current OpenSSL DTLS
API consumes one contiguous plaintext record. Consequently, borrowing the
application's video buffer or passing an mbuf chain directly to the existing
DTLS callback cannot remove all copies safely. The implemented changes remove
copies or allocations only where the lifetime is provably synchronous.

The motivating ARM64 profiles also put a strict ceiling on allocator work. In
the 25 DataChannel case, `__libc_malloc` was at most 1.71% inclusive and 0.51%
self, while `m_copydata` was 0.08% self. Glibc tcache was already serving small
allocations. A general mbuf pool cannot be a large CPU win under that profile;
packet count and DTLS AES-GCM dominate.

## Implemented paths

### AF_CONN output scratch

`sctp_userspace_conn_output_mbuf()` chooses one of three paths:

1. pass a single contiguous mbuf directly to the synchronous callback;
2. flatten a short chain into a 2 KiB per-thread scratch slot;
3. use the original heap fallback for an oversized packet or same-thread
   callback re-entry.

The scratch slot is a deliberately one-element pool. AF_CONN output callbacks
are synchronous, and a re-entrancy guard makes a nested callback use the heap
instead of corrupting the outer packet. This removes per-packet `malloc/free`
without adding a shared-pool lock or changing callback ownership.

### Borrowed pure SACK input

`usrsctp_conninput()` wraps an exact, single SACK or NR-SACK packet in a
read-only external mbuf. The caller's bytes remain valid for the complete
synchronous call. All DATA packets and mixed/control packets retain the normal
copying path because DATA can be queued for reassembly or delivery after
`usrsctp_conninput()` returns.

Checksum validation no longer writes zero into the received common header and
then restores it. It hashes the prefix, four zero bytes, and suffix instead.
This makes the borrowed storage truly read-only and avoids dirtying its cache
line.

### Short send defer/flush

`USRSCTP_SENDV_DEFER_OUTPUT` queues one accepted message without running the
final association output pass. A following normal send releases the queued
messages, allowing independent DataChannel messages to share SCTP packets while
preserving their stream id, PPID, ordering, reliability, and message boundary.
`usrsctp_flush()` exists for the error path so an accepted prefix is never
stranded.

This flag is a short batching hint, not a transaction: send-buffer pressure,
control traffic, timers, or another serialized stack entry can still cause
output. The caller must serialize sends for the association and must not hold a
deferred batch across an event-loop turn.

## Build controls and diagnostics

The CMake controls are:

| Option | Default | Purpose |
|---|---:|---|
| `sctp_af_conn_output_scratch` | ON | direct/scratch AF_CONN output |
| `sctp_af_conn_output_scratch_size` | 2048 | bounded per-calling-thread storage |
| `sctp_borrow_sack_input` | ON | read-only pure-SACK input wrapper |
| `sctp_fast_path_stats` | OFF | atomic per-packet path counters |

Leave statistics off in CPU qualification runs. With them enabled,
`usrsctp_get_sender_fast_path_stats()` reports direct, scratch, heap, borrowed,
copied, deferred-send, and explicit-flush counts. The `features` bitmap states
which paths were compiled in even when counters are disabled.

## Memory-pool and zero-copy decisions

| Candidate | Decision | Reason and promotion condition |
|---|---|---|
| One TLS AF_CONN packet scratch slot | implemented | no shared lock; removes a known allocation; heap fallback is bounded and observable |
| General global mbuf/cluster pool | rejected now | allocator ceiling is low and a global free-list adds contention; reconsider only if target perf shows allocator self cost above 3-5% |
| Per-association mbuf slab | investigate only with evidence | may improve locality, but producer/SACK/timer threads can free on different threads and association teardown becomes more complex |
| Per-thread mbuf cache | rejected now | cross-thread frees cause imbalance; glibc tcache already provides the simple version |
| Borrow all inbound DTLS plaintext | unsafe | DATA may outlive the callback; needs an owned-buffer release callback threaded through reassembly and socket delivery |
| Borrow exact pure SACK | implemented | synchronous control processing and exact packet classifier give a bounded lifetime |
| Borrow application video until ACK | rejected | requires a new completion/cancellation API, pins large frames through loss, and still does not bypass DTLS flatten/encryption |
| Scatter/gather AF_CONN output | blocked by current DTLS API | useful only together with a DTLS record API/BIO that accepts and owns iovecs; changing only usrsctp moves the copy downstream |
| Coalesce several DataChannel messages | implemented as defer hint | reduces SCTP/DTLS/UDP packet work without merging browser-visible messages; must be weak-link gated by the caller |
| Pool application framing buffers | upper-layer work | it can help high-frame-rate 25-channel ingestion, but it is not a usrsctp allocation and must be measured separately |

## Qualification matrix

Measure sender CPU as CPU milliseconds per payload megabyte completed at the
receiver. Run ABBA repeats with the receiver binary fixed so the sender change
is isolated:

| Stage | scratch | borrowed SACK | deferred batch |
|---|---:|---:|---:|
| M0 | OFF | OFF | OFF |
| M1 | ON | OFF | OFF |
| M2 | ON | ON | OFF |
| M3 | ON | ON | ON |

Each stage must cover clean 4 x 10 Mbit/s, clean 25 x 1 Mbit/s, and the frozen
weak profile. Record delivered bytes, per-channel rates, SCTP/UDP packet count,
retransmissions, SRTT/cwnd/rwnd, EAGAIN, context switches, RSS, CRC/malformed
errors, complete frames, and recovery latency. Enable fast-path counters only
in a separate diagnostic run.

A path is promoted only when its clean median improves sender CPU/MB by at
least 3%, confidence intervals do not overlap excessive run noise, all clean
rate/integrity gates pass, and weak-path delivery, fairness, recovery, and
memory do not regress materially. A sub-3% result can be retained only when it
removes an identified pathological allocation without raising complexity at
runtime.

## Expected ceiling

This work is not the sender's silver bullet. On the measured Cortex-A53 host,
software AES-GCM alone occupied roughly 37-45% of cycles, and 25 x 1 Mbit/s
created 6.25 times as many frames and 6.91 times as many context switches per
useful MB than 4 x 10 Mbit/s. The most promising transport lever is therefore
fewer SCTP/DTLS/UDP packets per unchanged DataChannel message, followed by
hardware AES-GCM. A generic allocator pool is expected to save at most the
low-single-digit allocator ceiling and can easily lose that gain to locks and
cache migration.
