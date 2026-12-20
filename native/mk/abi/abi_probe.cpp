// mk/abi/abi_probe.cpp - vtable layout probe of `make abi-check` (PLAN_1TO1.md 2.2 item 3).
//
// The engine and the game modules talk through the SDK interfaces below (holders filled by
// define_interface / SetMasterDatabase, IClientShell / IServerShell implemented by the game).
// A vtable slot that moves between two compilations is a silent mismatch: the engine calls one
// method and the game runs another. mk/game.mk (abi-check) compiles this file with
//   -Xclang -fdump-vtable-layouts
// six times - the engine's flags, CShell's and Object's, each with CA_CONFIG=final and =release -
// and mk/abi_check.sh requires all dumps to be identical: _FINAL must not change any interface
// layout, and the engine must see the same layouts as the game modules.
//
// Each probe class derives from one interface and has a key function defined here, so its
// vtable (and the interface's layout as its primary base) is emitted and dumped.
#include "ltbasedefs.h"
#include "ltmodule.h"
#include "iltcsbase.h"
#include "iltclient.h"
#include "iltserver.h"
#include "iclientshell.h"
#include "iservershell.h"
#include "iltcommon.h"
#include "iltmodel.h"
#include "iltphysics.h"
#include "iltsoundmgr.h"
#include "iltvideomgr.h"
#include "iltdrawprim.h"
#include "ilttexinterface.h"
#include "iltfontmanager.h"
#include "iltcursor.h"
#include "iltrenderstyles.h"
#include "iltrendermgr.h"
#include "iltbenchmark.h"
#include "iltmessage.h"
#include "iltmath.h"
#include "ilttransform.h"
#include "iltspritecontrol.h"
#include "ilttexturestring.h"
#include "iltstream.h"
#include "ilocalemanager.h"
#include "i_sys_font_mgr.h"
#include "imodel_manip.h"
#include "iaggregate.h"
#include "iltbaseclass.h"

#define ABI_PROBE(T) \
	struct AbiProbe_##T : public T { virtual void abi_probe_key(); }; \
	void AbiProbe_##T::abi_probe_key() {}

ABI_PROBE(IClientShell)
ABI_PROBE(IServerShell)
ABI_PROBE(ILTCSBase)
ABI_PROBE(ILTClient)
ABI_PROBE(ILTServer)
ABI_PROBE(ILTCommon)
ABI_PROBE(ILTModel)
ABI_PROBE(ILTModelClient)
ABI_PROBE(ILTPhysics)
ABI_PROBE(ILTClientPhysics)
ABI_PROBE(ILTServerPhysics)
ABI_PROBE(ILTSoundMgr)
ABI_PROBE(ILTClientSoundMgr)
ABI_PROBE(ILTVideoMgr)
ABI_PROBE(ILTDrawPrim)
ABI_PROBE(ILTTexInterface)
ABI_PROBE(ILTFontManager)
ABI_PROBE(ILTCursor)
ABI_PROBE(ILTCursorInst)
ABI_PROBE(ILTRenderStyles)
ABI_PROBE(ILTRenderMgr)
ABI_PROBE(ILTBenchmarkMgr)
ABI_PROBE(ILTMessage_Read)
ABI_PROBE(ILTMessage_Write)
ABI_PROBE(ILTMath)
ABI_PROBE(ILTTransform)
ABI_PROBE(ILTSpriteControl)
ABI_PROBE(ILTTextureString)
ABI_PROBE(ILTStream)
ABI_PROBE(ILocaleManager)
ABI_PROBE(ISysFont)
ABI_PROBE(ISysFontManager)
ABI_PROBE(IModelManipulator)
ABI_PROBE(IModelManipulatorClient)
ABI_PROBE(IAggregate)
ABI_PROBE(ILTBaseClass)
