#!/bin/sh
# Renders the verification images into samples/ (headless, offscreen Metal).
set -e
cd "$(dirname "$0")"
V=./build/caviewer
G="${GAME:-/path/to/CombatArms/Game}"
O=samples
mkdir -p "$O"
ANI="$G/GUNS_M_PV_AR/ANI_AR_M4A1_SH.LTB"
PV="$G/GUNS_M_PV_AR/PV_AR_M4A1_SH.LTB"
HAND="$G/CHARS_M_HAND/NORMAL_M_HAND.LTB"
BODY="$G/CHARS_M_BODY/CM_BODY_ALPHATEAM_KI.LTB"
FACE="$G/CHARS_M_FACE/CM_FC_ALPHATEAM_KI.LTB"
S="--size 1280x800"

# 1) first-person weapon + arms, reload at t=0 and t=1.0
#    a) engine "really close" view: identity view, PVModelFOV 50, WEAPONS.TXT Pos
$V "$ANI" --anim reload --time 0   --pvpos 0.3,-0.6,1.15 $S --png $O/m4a1_pv_reload_t0.png
$V "$ANI" --anim reload --time 1.0 --pvpos 0.3,-0.6,1.15 $S --png $O/m4a1_pv_reload_t1.png
#    b) orbit camera behind/left of the player, same framing for both frames
$V "$ANI" --anim reload --time 0   --yaw 235 --pitch 25 $S --png $O/m4a1_orbit_reload_t0.png
$V "$ANI" --anim reload --time 1.0 --yaw 235 --pitch 25 $S --png $O/m4a1_orbit_reload_t1.png
# 2) game composition: PV weapon model (anims from child ANI_*) + hands model,
#    textures resolved from WEAPONS.TXT / MODELBUTES.TXT
$V "$PV" --attach "$HAND" --anim idle_0 --time 0.5 --pvpos 0.3,-0.6,1.15 $S --png $O/m4a1_pv_hands_attach.png
# 3) texture orientation proof: left receiver markings must read left-to-right
$V "$PV" --anim idle_0 --yaw -90 --pitch 0 --target 0.3,-0.25,1.05 --dist 0.9 $S --png $O/m4a1_markings_closeup.png
# 4) character body + face, animation from child model ST_M_CHILD.LTB
$V "$BODY" --attach "$FACE" --anim I_info --time 2 --size 800x1000 --png $O/body_alphateam_I_info.png
# 5) lower-body run + upper-body aim blended through the "upper" weight set
$V "$BODY" --attach "$FACE" --anim LRF --blend URFRAmF --wset upper --time 0.3 --yaw 40 --size 800x1000 \
   --png $O/body_alphateam_run_blend.png
# 6) skinning debug: per-bone colours
$V "$BODY" --anim LRF --blend URFRAmF --wset upper --time 0.3 --yaw 40 --shade weights --size 800x1000 \
   --png $O/body_alphateam_weights.png
echo "samples written to $O/"
