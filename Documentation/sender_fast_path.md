# AF_CONN sender fast path

This fork carries a small, benchmarkable fast path for the libkvswebrtc
DataChannel sender. The target is one AF_CONN SCTP association carrying several
DataChannels over DTLS. The safe single-mbuf output path is always enabled;
the more speculative scratch and borrowed-input paths are opt-in. None of the
paths changes SCTP, DCEP, DTLS, or browser-visible DataChannel semantics.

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

### Rejected send defer/flush experiment

An earlier experiment added `USRSCTP_SENDV_DEFER_OUTPUT` and `usrsctp_flush()`
to postpone the final association output pass across a short group of
independent DataChannel writes. It preserved stream ids, PPIDs, reliability,
ordering, and message boundaries, but the target-host A/B result was strongly
negative for the important 25 x 1 Mbit/s case.

The experiment reduced CPU in the application send-pump thread while moving
more output work into the connection listener, SACK, and timer contexts. Total
sender CPU/MB increased by 19.69% versus the pre-fast-path baseline and by
23.74% versus scratch plus borrowed-SACK. Weak-link CPU also regressed by 2.06%.
The public flag, flush API, counters, and SDK integration were therefore removed
rather than left as a risky dormant feature.

## Build controls and diagnostics

The CMake controls are:

| Option | Default | Purpose |
|---|---:|---|
| direct single-mbuf output | always on | pass caller-owned synchronous output straight to the AF_CONN callback |
| `sctp_af_conn_output_scratch` | OFF | flatten short multi-mbuf output in one 2 KiB TLS slot |
| `sctp_af_conn_output_scratch_size` | 2048 | bounded per-calling-thread storage |
| `sctp_borrow_sack_input` | OFF | read-only pure-SACK input wrapper |
| `sctp_fast_path_stats` | OFF | atomic per-packet path counters |

Leave statistics off in CPU qualification runs. With them enabled,
`usrsctp_get_sender_fast_path_stats()` reports direct, scratch, heap, borrowed,
and copied packet and byte counts. The `features` bitmap states which paths
were compiled in even when counters are disabled. Counters are process-wide;
reset them only while traffic is stopped.

## Memory-pool and zero-copy decisions

| Candidate | Decision | Reason and promotion condition |
|---|---|---|
| Direct single-mbuf AF_CONN output | promoted | synchronous callback lifetime makes this a real zero-copy boundary; tiny implementation and +2.59% CPU/MB in 4 x 10, neutral elsewhere |
| One TLS AF_CONN packet scratch slot | experimental, default OFF | no shared lock and bounded heap fallback, but target results were mixed and below the promotion gate |
| General global mbuf/cluster pool | rejected now | allocator ceiling is low and a global free-list adds contention; reconsider only if target perf shows allocator self cost above 3-5% |
| Per-association mbuf slab | investigate only with evidence | may improve locality, but producer/SACK/timer threads can free on different threads and association teardown becomes more complex |
| Per-thread mbuf cache | rejected now | cross-thread frees cause imbalance; glibc tcache already provides the simple version |
| Borrow all inbound DTLS plaintext | unsafe | DATA may outlive the callback; needs an owned-buffer release callback threaded through reassembly and socket delivery |
| Borrow exact pure SACK | experimental, default OFF | synchronous control processing and exact packet classifier give a bounded lifetime; clean 25 x 1 improved, weak-link CPU and goodput regressed |
| Borrow application video until ACK | rejected | requires a new completion/cancellation API, pins large frames through loss, and still does not bypass DTLS flatten/encryption |
| Scatter/gather AF_CONN output | blocked by current DTLS API | useful only together with a DTLS record API/BIO that accepts and owns iovecs; changing only usrsctp moves the copy downstream |
| Defer several independent sends | removed after A/B | moved work to receive/timer contexts and regressed 25 x 1 CPU/MB by 19.69% |
| Pool application framing buffers | upper-layer work | it can help high-frame-rate 25-channel ingestion, but it is not a usrsctp allocation and must be measured separately |

## Qualification matrix

Sender CPU was measured as CPU milliseconds per payload megabyte completed at
the receiver. The receiver binary was fixed and the sender stages were
interleaved. Values below are medians; positive percentages are reductions
versus B0.

| Stage | Change | 4 x 10 CPU ms/MB | 25 x 1 CPU ms/MB | weak CPU ms/MB | weak goodput Mbit/s |
|---|---|---:|---:|---:|---:|
| B0 | previous fork | 138.764 | 205.688 | 175.712 | 23.411 |
| M0 | direct output only | 135.169 (+2.59%) | 206.073 (-0.19%) | 175.199 (+0.29%) | 24.100 |
| M1 | M0 + TLS scratch | 137.160 (+1.16%) | 203.195 (+1.21%) | 175.518 (+0.11%) | 24.078 |
| M2 | M1 + borrowed SACK | 136.568 (+1.58%) | 198.958 (+3.27%) | 178.345 (-1.50%) | 23.156 |
| M3 | M2 + deferred sends | 134.936 (+2.76%) | 246.181 (-19.69%) | 179.333 (-2.06%) | 23.683 |

All clean runs met exact aggregate and per-channel rate gates with fairness
1.0, zero CRC failures, zero malformed messages, and no active incomplete
frames at shutdown. The weak case intentionally offered 40 Mbit/s into a
30 Mbit/s / 0.5% loss path; it retained zero CRC and malformed failures and no
active incomplete frames at shutdown. Historical incomplete-frame expirations
under overload/loss are expected and were not misreported as corruption.

A path is promoted only when its clean median improves sender CPU/MB by at
least 3%, confidence intervals do not overlap excessive run noise, all clean
rate/integrity gates pass, and weak-path delivery, fairness, recovery, and
memory do not regress materially. A sub-3% result can be retained only when it
removes an identified pathological allocation without raising complexity at
runtime. M0 meets the narrow low-complexity exception; M1 and M2 remain explicit
diagnostic options; M3 failed and was deleted.

## Expected ceiling

This work is not the sender's silver bullet. On the measured Cortex-A53 host,
software AES-GCM alone occupied roughly 37-45% of cycles, and 25 x 1 Mbit/s
created 6.25 times as many frames and 6.91 times as many context switches per
useful MB than 4 x 10 Mbit/s. The most promising transport lever is therefore
fewer SCTP/DTLS/UDP packets per unchanged DataChannel message, followed by
hardware AES-GCM. A generic allocator pool is expected to save at most the
low-single-digit allocator ceiling and can easily lose that gain to locks and
cache migration.
