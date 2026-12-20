# mk/contents.mk - defines of the Release_BR / Final_BR property sheets, shared by the engine and
# the game.
#
# Every Windows project of the client (EXE_Engine, ClientShellDLL, Object, ClientFxDLL, ...)
# inherits VSProperties/Release_BR.vsprops, which inherits Source/src/Shared/VSProperties/
# Contents_BR.vsprops. Several of these switches change engine <-> game interfaces, so the engine
# and the game modules must be built with the same set:
#   _USE_EAC      IClientShell vtable (EasyAntiCheat methods, iclientshell.h:383)
#   _WINDOW_MODE  IClientShell vtable (iclientshell.h:393), LTEVENT_WINDOW_MOVE (ltcodes.h:162)
#   _SinglePlay   NETFLAG_USED_AIMYAW (ltcodes.h:323), CServerMgr::SendServerAppMessage
#
# native port: _USE_EAC is NOT defined (EasyAntiCheat is not ported, NATIVE_PORT.md decision 6);
# it is left out on both sides, so the IClientShell vtable stays consistent.

RELEASE_BR_BASE_DEFS := -D__BR -DVERSION_BR -DNOT_CHECK_MODULE_INTEGRITY -DDISABLE_SECURE_MACRO -DDISABLE_SECURE_LIB_LINK
FINAL_BR_EXTRA_DEFS := -D_FINAL -D__FINAL
RELEASE_BR_DEFS := $(RELEASE_BR_BASE_DEFS)

# CA_CONFIG=final (mk/config.mk, PLAN_1TO1.md K1): VSProperties/Final_BR.vsprops defines
#   __BR;VERSION_BR;_ENABLE_XIGNCODE;CHECK_MODULE_INTEGRITY;ENABLE_SECURE_MACRO;ENABLE_SECURE_LIB_LINK;_FINAL;__FINAL
# Only _FINAL and __FINAL are taken: XignCode, the module integrity check and the WinLicense
# SecureEngine macros/library are not ported, so Release_BR's NOT_CHECK_MODULE_INTEGRITY and
# DISABLE_SECURE_* stay. (The Final_BR configurations of the game .vcproj files compile the same
# sources with the same project defines as Release_BR; they only add the EAC include directory.)
ifeq ($(CA_CONFIG),final)
RELEASE_BR_DEFS += $(FINAL_BR_EXTRA_DEFS)
endif

# Contents_BR.vsprops, in its order (duplicates removed), without _USE_EAC.
CONTENTS_BR_DEFS := -D_NEW_CLIENT_TYPE -D_KEEPALIVE_CLIENT -D_RoomNameChange -DCA_DISABLE_SHIFTING -DADD_BANNER \
    -D_SALE_PROMOTION -D_SeasonalRanking -D_HourlyLobbyChatLog -D_RentSystem -DFREEITEM_ROTATION \
    -D_PERK_RENEWAL_ -D_ItemGrade -D_DISCARD_ -D_PVE_CABIN2_ -DMYST_CHOICE -D_MGM -D_GH -D_GM_CLIENT_TYPE \
    -DCOVER_MARK -D_HISEC_MSG_ -DDT_SYSTEM -D_Name_BG_ -D_GearOption -D_WINDOW_MODE -D_STRICT_CHECK_DEVICELOST \
    -D_USE_Direct3D9Ex -D_AUTO_EQUIP_ -DSNOWBALL_RECOVER -D_WeaponOptionEX -DINGAME_EQUIP_INFO -D_MonthlyPass \
    -D_GM_NickCheck -D_SinglePlay -D_OFCR -D_Ladder -DCOMBAT_MARBLE -D_renew_SinglePlay -D_BotTutorial \
    -D_GROUP_INBOX -DDISPLAY_ITEM_COUNT -D_REMOVE_CONVERT -DPC_ROOM_IP -DFREEPASS_GOLD -D_EchoServer \
    -DBUY_NORMAL -D_MILMAN2_GAME_ROOM_PORT -D__BR
