No patches were needed to vendor Luau 0.746 for UE 5.8 / MSVC 14.44. Warnings
that upstream's own code trips under UE's default warning level are relaxed at
the module level in LuauLib.Build.cs instead of by editing upstream/ in place.

One source change since then:

0001-mantle-interrupt-plain-string-find.patch
    string.find(s, needle, init, true) with a long needle that almost matches
    everywhere held the thread for minutes: lmemfind() never asked the
    interrupt. It now asks before each comparison of 256 bytes or more whose
    first bytes match, as match() already does before each pattern step.
    Results are the same. Marked "MANTLE (0001)" in VM/src/lstrlib.cpp.

If a genuine source change ever becomes unavoidable, it belongs here as a
.patch file plus a note on what it does and why upstream cannot take it --
never as a hand-edit inside upstream/.
