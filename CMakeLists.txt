cmake_minimum_required(VERSION 3.15)

################################################################################

project(Coop
	VERSION 0.11.47.0
	DESCRIPTION "Crysis co-op campaign"
	HOMEPAGE_URL "https://github.com/SeniorStackOverflow/crysis-coop"
	LANGUAGES CXX RC
)

################################################################################

if(NOT MSVC)
	# Crysis requires MSVC ABI
	message(FATAL_ERROR "MSVC is the only supported compiler!")
endif()

if(NOT CMAKE_MSVC_RUNTIME_LIBRARY)
	# use statically linked MSVC runtime library
	# we don't want to bother our users with installing additional Visual C++ Redistributable
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

################################################################################

# prepare files in Crysis/Mods/MyMod/
# PROJECT_BINARY_DIR is expected to be either Bin32/ or Bin64/ inside Crysis/Mods/MyMod/
# Crysis Coop: the engine lets a friend in only with exactly the host's mod
# version (info.xml): major.minor.patch, the same string tools/package.ps1 writes
set(COOP_MOD_VERSION "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}")
configure_file(info.xml.in ${PROJECT_BINARY_DIR}/../info.xml)
configure_file(logo.jpg ${PROJECT_BINARY_DIR}/../logo.jpg COPYONLY)

configure_file(project.h.in ${PROJECT_BINARY_DIR}/project.h)

# Crysis Coop: the build id (Docs/VERSIONING.md): the commit this build is made
# from, "+changes" when the working tree differs from it. build_coop.bat
# configures anew every time; only Code/Mod/CoopBuildId.cpp includes it
set(COOP_BUILD_ID "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
	execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
		WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE COOP_COMMIT RESULT_VARIABLE COOP_GIT_RESULT
		OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
	if(COOP_GIT_RESULT EQUAL 0 AND COOP_COMMIT)
		# (what the mod is made of, new files too - as tools/package.ps1 checks)
		execute_process(COMMAND "${GIT_EXECUTABLE}" status --porcelain -- Mod Code Launcher Installer
			CMakeLists.txt info.xml.in project.h.in build_id.h.in
			WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE COOP_GIT_CHANGES ERROR_QUIET)
		set(COOP_BUILD_ID "${COOP_COMMIT}")
		if(COOP_GIT_CHANGES)
			string(APPEND COOP_BUILD_ID "+changes")
		endif()
	endif()
endif()
configure_file(build_id.h.in ${PROJECT_BINARY_DIR}/build_id.h)

################################################################################

add_library(${CMAKE_PROJECT_NAME} MODULE
	Code/Mod/AVMine.cpp
	Code/Mod/Actor.cpp
	Code/Mod/Alien.cpp
	Code/Mod/AmmoParams.cpp
	Code/Mod/AmmoPickup.cpp
	Code/Mod/Automatic.cpp
	Code/Mod/Beam.cpp
	Code/Mod/Binocular.cpp
	Code/Mod/Bullet.cpp
	Code/Mod/BulletTime.cpp
	Code/Mod/Burst.cpp
	Code/Mod/C4.cpp
	Code/Mod/C4Detonator.cpp
	Code/Mod/C4Projectile.cpp
	Code/Mod/Charge.cpp
	Code/Mod/Claymore.cpp
	Code/Mod/ClientSynchedStorage.cpp
	Code/Mod/CoopAI.cpp
	Code/Mod/CoopCloud.cpp
	Code/Mod/CoopHeap.cpp
	Code/Mod/CoopMenu.cpp
	Code/Mod/CoopRelay.cpp
	Code/Mod/CoopRevive.cpp
	Code/Mod/CoopPak.cpp
	Code/Mod/CoopProps.cpp
	Code/Mod/CoopAgent.cpp
	Code/Mod/CoopBuildId.cpp
	Code/Mod/CoopJpeg.cpp
	Code/Mod/CoopSave.cpp
	Code/Mod/CoopSound.cpp
	Code/Mod/CoopSoundMeter.cpp
	Code/Mod/CoopText.cpp
	Code/Mod/CoopWebSocket.cpp
	Code/Mod/CompatibilityAlienMovementController.cpp
	Code/Mod/DebugGun.cpp
	Code/Mod/Detonate.cpp
	Code/Mod/DllMain.cpp
	Code/Mod/EMPField.cpp
	Code/Mod/Environment/BattleDust.cpp
	Code/Mod/Environment/FlowTornado.cpp
	Code/Mod/Environment/Shake.cpp
	Code/Mod/Environment/Tornado.cpp
	Code/Mod/Fists.cpp
	Code/Mod/FlashAnimation.cpp
	Code/Mod/FlowItemAnimation.cpp
	Code/Mod/FlowVehicleNodes.cpp
	Code/Mod/FreezingBeam.cpp
	Code/Mod/Game.cpp
	Code/Mod/GameActions.cpp
	Code/Mod/GameCVars.cpp
	Code/Mod/GameDll.cpp
	Code/Mod/GameDll.rc
	Code/Mod/GameFactory.cpp
	Code/Mod/GameRules.cpp
	Code/Mod/GameRulesClientServer.cpp
	Code/Mod/GrabHandler.cpp
	Code/Mod/GunTurret.cpp
	Code/Mod/HUD/GameFlashAnimation.cpp
	Code/Mod/HUD/GameFlashLogic.cpp
	Code/Mod/HUD/HUD.cpp
	Code/Mod/HUD/HUDAirStrike.cpp
	Code/Mod/HUD/HUDCommon.cpp
	Code/Mod/HUD/HUDCrosshair.cpp
	Code/Mod/HUD/HUDInterfaceEffects.cpp
	Code/Mod/HUD/HUDMissionObjectiveSystem.cpp
	Code/Mod/HUD/HUDObituary.cpp
	Code/Mod/HUD/HUDObject.cpp
	Code/Mod/HUD/HUDPDA.cpp
	Code/Mod/HUD/HUDPowerStruggle.cpp
	Code/Mod/HUD/HUDRadar.cpp
	Code/Mod/HUD/HUDScopes.cpp
	Code/Mod/HUD/HUDScore.cpp
	Code/Mod/HUD/HUDSilhouettes.cpp
	Code/Mod/HUD/HUDSoundImpl.cpp
	Code/Mod/HUD/HUDTagNames.cpp
	Code/Mod/HUD/HUDTextArea.cpp
	Code/Mod/HUD/HUDTextChat.cpp
	Code/Mod/HUD/HUDTextEvents.cpp
	Code/Mod/HUD/HUDVehicleInterface.cpp
	Code/Mod/HUD/HUDWeaponAccessories.cpp
	Code/Mod/HUD/ScriptBind_HUD.cpp
	Code/Mod/HUD/Tweaks/HUDTweakMenu.cpp
	Code/Mod/HUD/Tweaks/TweakCommon.cpp
	Code/Mod/HUD/Tweaks/TweakMenu.cpp
	Code/Mod/HUD/Tweaks/TweakMetadata.cpp
	Code/Mod/HUD/Tweaks/TweakMetadataCVAR.cpp
	Code/Mod/HUD/Tweaks/TweakMetadataLUA.cpp
	Code/Mod/HUD/Tweaks/TweakTraverser.cpp
	Code/Mod/HomingMissile.cpp
	Code/Mod/Hunter.cpp
	Code/Mod/IronSight.cpp
	Code/Mod/Item.cpp
	Code/Mod/ItemAccessory.cpp
	Code/Mod/ItemClientServer.cpp
	Code/Mod/ItemDualWield.cpp
	Code/Mod/ItemEffect.cpp
	Code/Mod/ItemEvents.cpp
	Code/Mod/ItemParams.cpp
	Code/Mod/ItemResource.cpp
	Code/Mod/ItemScheduler.cpp
	Code/Mod/ItemSharedParams.cpp
	Code/Mod/ItemView.cpp
	Code/Mod/Lam.cpp
	Code/Mod/LaptopUtil.cpp
	Code/Mod/MPTutorial.cpp
	Code/Mod/Melee.cpp
	Code/Mod/Menus/CreateGame.cpp
	Code/Mod/Menus/FlashMenuObject.cpp
	Code/Mod/Menus/FlashMenuObjectOptions.cpp
	Code/Mod/Menus/FlashMenuObjectProfiles.cpp
	Code/Mod/Menus/FlashMenuObjectSingleplayer.cpp
	Code/Mod/Menus/FlashMenuScreen.cpp
	Code/Mod/Menus/GameNetworkProfile.cpp
	Code/Mod/Menus/MPHub.cpp
	Code/Mod/Menus/MPLobbyUI.cpp
	Code/Mod/Menus/MultiplayerMenu.cpp
	Code/Mod/Menus/OptionsManager.cpp
	Code/Mod/Menus/QuickGame.cpp
	Code/Mod/NanoSuit.cpp
	Code/Mod/NetInputChainDebug.cpp
	Code/Mod/NetPlayerInput.cpp
	Code/Mod/Nodes/FlowActorSensor.cpp
	Code/Mod/Nodes/CoopFlowNodes.cpp
	Code/Mod/Nodes/FlowFadeNode.cpp
	Code/Mod/Nodes/FlowHitInfoNode.cpp
	Code/Mod/Nodes/FlowNanoSuitNodes.cpp
	Code/Mod/Nodes/FlowPlayerStagingNode.cpp
	Code/Mod/Nodes/FlowPostFXNodes.cpp
	Code/Mod/Nodes/HUDNodes.cpp
	Code/Mod/Nodes/MPNodes.cpp
	Code/Mod/Nodes/WeaponNodes.cpp
	Code/Mod/Observer.cpp
	Code/Mod/OffHand.cpp
	Code/Mod/Plant.cpp
	Code/Mod/Player.cpp
	Code/Mod/PlayerFeature.cpp
	Code/Mod/PlayerInput.cpp
	Code/Mod/PlayerMovement.cpp
	Code/Mod/PlayerMovementController.cpp
	Code/Mod/PlayerRotation.cpp
	Code/Mod/PlayerView.cpp
	Code/Mod/Projectile.cpp
	Code/Mod/Radio.cpp
	Code/Mod/Rapid.cpp
	Code/Mod/ReferenceWeapon.cpp
	Code/Mod/Rock.cpp
	Code/Mod/Rocket.cpp
	Code/Mod/RocketLauncher.cpp
	Code/Mod/SPAnalyst.cpp
	Code/Mod/Scan.cpp
	Code/Mod/Scope.cpp
	Code/Mod/Scout.cpp
	Code/Mod/ScreenEffects.cpp
	Code/Mod/ScriptBind_Actor.cpp
	Code/Mod/ScriptBind_Game.cpp
	Code/Mod/ScriptBind_GameRules.cpp
	Code/Mod/ScriptBind_Item.cpp
	Code/Mod/ScriptBind_Weapon.cpp
	Code/Mod/ScriptControlledPhysics.cpp
	Code/Mod/ScriptUtils.cpp
	Code/Mod/ServerSynchedStorage.cpp
	Code/Mod/Shark.cpp
	Code/Mod/SharkMovementController.cpp
	Code/Mod/ShotValidator.cpp
	Code/Mod/Shotgun.cpp
	Code/Mod/Single.cpp
	Code/Mod/SingleTG.cpp
	Code/Mod/SoundMoods.cpp
	Code/Mod/StdAfx.cpp
	Code/Mod/SynchedStorage.cpp
	Code/Mod/TacBullet.cpp
	Code/Mod/TagBullet.cpp
	Code/Mod/Throw.cpp
	Code/Mod/ThrowableWeapon.cpp
	Code/Mod/TracerManager.cpp
	Code/Mod/Trooper.cpp
	Code/Mod/VehicleActionAutomaticDoor.cpp
	Code/Mod/VehicleActionDeployRope.cpp
	Code/Mod/VehicleActionEntityAttachment.cpp
	Code/Mod/VehicleActionLandingGears.cpp
	Code/Mod/VehicleClient.cpp
	Code/Mod/VehicleDamageBehaviorBurn.cpp
	Code/Mod/VehicleDamageBehaviorCameraShake.cpp
	Code/Mod/VehicleDamageBehaviorCollisionEx.cpp
	Code/Mod/VehicleDamageBehaviorExplosion.cpp
	Code/Mod/VehicleDamageBehaviorTire.cpp
	Code/Mod/VehicleMovementAmphibious.cpp
	Code/Mod/VehicleMovementBase.cpp
	Code/Mod/VehicleMovementHelicopter.cpp
	Code/Mod/VehicleMovementHovercraft.cpp
	Code/Mod/VehicleMovementStdBoat.cpp
	Code/Mod/VehicleMovementStdWheeled.cpp
	Code/Mod/VehicleMovementTank.cpp
	Code/Mod/VehicleMovementTweaks.cpp
	Code/Mod/VehicleMovementVTOL.cpp
	Code/Mod/VehicleMovementWarrior.cpp
	Code/Mod/VehicleWeapon.cpp
	Code/Mod/Voting.cpp
	Code/Mod/Weapon.cpp
	Code/Mod/WeaponAttachmentManager.cpp
	Code/Mod/WeaponClientServer.cpp
	Code/Mod/WeaponEvent.cpp
	Code/Mod/WeaponInput.cpp
	Code/Mod/WeaponSystem.cpp
	Code/Mod/WorkOnTarget.cpp
)

################################################################################

# dependencies of .rc files are not tracked automatically
# https://gitlab.kitware.com/cmake/cmake/-/issues/16479
set(GAME_DLL_RC_DEPENDENCIES
	${PROJECT_BINARY_DIR}/project.h
)

set_source_files_properties(Code/Mod/GameDll.rc PROPERTIES OBJECT_DEPENDS "${GAME_DLL_RC_DEPENDENCIES}")

################################################################################

# C++ version
set_property(TARGET ${CMAKE_PROJECT_NAME} PROPERTY CXX_STANDARD 20)

target_include_directories(${CMAKE_PROJECT_NAME}
	PRIVATE
		Code/CryEngine/CryAction
		Code/CryEngine/CryCommon
		Code/Mod
		${PROJECT_BINARY_DIR}
)

# Crysis Coop: linker map for symbolizing C1-Launcher crash reports
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE "/MAP:${PROJECT_BINARY_DIR}/Coop.map")

################################################################################

# Crysis Coop: CrysisCoop.exe, the launcher (the game with the mod)
add_executable(CrysisCoop WIN32
	Launcher/Launcher.cpp
	Launcher/Launcher.rc
	Launcher/Update.cpp
	Launcher/Mcp.cpp
)

set_source_files_properties(Launcher/Launcher.rc PROPERTIES OBJECT_DEPENDS
	"${PROJECT_BINARY_DIR}/project.h;${CMAKE_CURRENT_SOURCE_DIR}/Launcher/CrysisCoop.ico")

target_include_directories(CrysisCoop PRIVATE ${PROJECT_BINARY_DIR})
target_compile_definitions(CrysisCoop PRIVATE UNICODE _UNICODE)
# the Russian messages are UTF-8
target_compile_options(CrysisCoop PRIVATE /utf-8)
target_link_libraries(CrysisCoop PRIVATE version winhttp bcrypt ws2_32)

################################################################################

# Crysis Coop: CoopTestHook.dll, the autotester's window hook for the test
# games it starts (tests/autotest; never shipped)
add_library(CoopTestHook SHARED tests/autotest/hook/CoopTestHook.cpp)
target_compile_definitions(CoopTestHook PRIVATE UNICODE _UNICODE)
