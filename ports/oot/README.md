# OoT native-clean recipe

This recipe follows the SM64 pinned-source/private-build model. It does not
pretend that OoT supports the SM64 desktop ABI or NO_SEGMENTED_MEMORY.
The existing in-process OoT GLES library remains pinned independently of
the platform recipe. See the port's docs/NATIVE-CLEAN.md.

The three actions in tools/oot-native-port.py are preflight, build and verify.
Inputs are the pinned clean OoT port, prepared zeldaret reference, renderer
source, release-derived BananaOS SDK, dependencies, verified ROM, private
base cart, native audio helper, local renderer library package and new
private output directory. The same ARM64 source and renderer validations
apply as before. No worker or graphical IPC is used.

For a later local build, --reuse-from points at a previous complete private
output; unit and cart checks decide reuse rather than blindly copying.
No generated game content should be committed, cached by Actions, uploaded
as artifacts or made public. The private-input CI may build on an ephemeral
runner; only non-content receipts are retained. The 20 Hz target is a
baseline, not a measured result. The current diagnostic recipe does not
approve remaining semantic layout changes or certify bootability.

Use the existing ARM32 port as a reference and test the new isolated
installation on the device before merging or changing the stable branch.
