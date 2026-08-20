# usrsctp
[![Coverity Scan Build Status](https://scan.coverity.com/projects/13430/badge.svg)](https://scan.coverity.com/projects/usrsctp)

![GitHub Actions Build Status (CMake-based build only)](https://github.com/sctplab/usrsctp/workflows/Build%20with%20CMake/badge.svg)

This is a userland SCTP stack supporting FreeBSD, OpenBSD, Linux, Mac OS X and Windows.

See [manual](Manual.md) for more information.

The KyL0N fork's AF_CONN/DataChannel sender fast-path design and its zero-copy
and memory-pool boundaries are documented in
[Documentation/sender_fast_path.md](Documentation/sender_fast_path.md).

The status of continuous integration testing is available from our [Buildbot](http://buildbot.nplab.de:18010/#/console).
