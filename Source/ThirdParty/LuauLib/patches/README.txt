No patches were needed to vendor Luau 0.746 for UE 5.8 / MSVC 14.44. Warnings
that upstream's own code trips under UE's default warning level are relaxed at
the module level in LuauLib.Build.cs instead of by editing upstream/ in place.

Two source changes since then, to be replayed in order:

0001-mantle-interrupt-plain-string-find.patch
    string.find(s, needle, init, true) with a long needle that almost matches
    everywhere held the thread for minutes: lmemfind() never asked the
    interrupt. It now asks before each comparison of 256 bytes or more whose
    first bytes match, as match() already does before each pattern step.
    Results are the same. Marked "MANTLE (0001)" in VM/src/lstrlib.cpp.

0002-mantle-count-native-work.patch
    One library call could hold the thread for minutes without asking the
    interrupt: string.split by a long needle that almost matches, table.sort on
    long strings that differ at the end. luaV_mantlework (VM/src/lvm.h) counts
    bytes of native work and calls the interrupt once per 16 KB of it. It is
    called wherever the work grows with the product of two sizes a script
    picks: string.split, find, match, gmatch and gsub (sets, %b, %1, %f,
    literal search, replacement items), string.unpack, table.sort, foreach,
    foreachi, find, concat, the slow path of move / insert / remove, string
    comparison and concatenation, and reading a number out of a string.
    Results are the same. A host whose interrupt counts its calls sees more of
    them, so a flat charge per element must stay well below the time that
    element takes (table.find charges more than a few bytes only for a value
    with a C __eq). Functions that are linear in one size per call are left alone: the
    host's interrupt looks at the clock often enough to stop a loop of them.
    Marked "MANTLE (0002)".

If a genuine source change ever becomes unavoidable, it belongs here as a
.patch file plus a note on what it does and why upstream cannot take it --
never as a hand-edit inside upstream/.
