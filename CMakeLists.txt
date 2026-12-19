cmake_minimum_required(VERSION 3.15)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)

if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()

if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
if(POLICY CMP0175)
    cmake_policy(SET CMP0175 NEW)
endif()
if(POLICY CMP0177)
    cmake_policy(SET CMP0177 NEW)
endif()

if(NOT Python3_FOUND)
    message(FATAL_ERROR "Python3 not found - required for build scripts")
endif()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(QUICK_BUILD "Disable sfizz, ffmpeg, gem and xz for a fast build" OFF)
option(ENABLE_TESTING "Enable end-to-end test suite" OFF)
option(ENABLE_SFIZZ "Enable sfizz for the [sfz~] object" ON)
option(ENABLE_FFMPEG "Enable ffmpeg support for ELSE and Gem audio/video objects" ON)
option(ENABLE_GEM "Enable Gem support" ON)
option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(ENABLE_PERFETTO "Enable Perfetto profiling (advanced)" OFF)
option(MACOS_LEGACY "Enable support for old macOS versions (lowers OSX_DEPLOYMENT TARGET and disables Metal" OFF)
option(VERBOSE "" OFF)

if(ENABLE_ASAN AND ENABLE_TSAN)
  message(FATAL_ERROR "ENABLE_ASAN and ENABLE_TSAN are mutually exclusive")
endif()

if(ENABLE_ASAN)
  add_compile_options(-fsanitize=address)
  add_link_options(-fsanitize=address)
endif()

if(ENABLE_TSAN)
  add_compile_options(-fsanitize=thread)
  add_link_options(-fsanitize=thread)
endif()

if(CMAKE_GENERATOR STREQUAL "Ninja" AND MSVC)
    target_compile_options(pd PRIVATE /EHsc)
endif()

if(APPLE)
option(NANOVG_METAL_IMPLEMENTATION "" ON)
else()
option(NANOVG_METAL_IMPLEMENTATION "" OFF)
endif()

option(NANOVG_GLES_IMPLEMENTATION "" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_EXTENSIONS OFF)

# Visiblity needs to be hidden for all plugin targets, otherwise loading both plugdata and plugdata-fx will cause problems. We later undo this for the standalone build, so that externals can load
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

set(JUCE_ENABLE_MODULE_SOURCE_GROUPS ON CACHE BOOL "" FORCE)

function(message)
    if (NOT MESSAGE_QUIET)
        _message(${ARGN})
    endif()
endfunction()

if(APPLE)
  set(CMAKE_XCODE_BUILD_SYSTEM "12" CACHE STRING "" FORCE)
  if("${CMAKE_SYSTEM_NAME}" MATCHES "iOS")
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "16.0")
      set(CMAKE_OSX_DEPLOYMENT_TARGET "16.0" CACHE STRING "Minimum iOS deployment version" FORCE)
    endif()
  else()
    # Xcode rejects deployment targets older than its SDK supports (e.g. macOS
    # 12.0 for Xcode 27), which makes CMake's compiler check fail. Use at least
    # the minimum supported by the active SDK.
    if(MACOS_LEGACY)
      set(_plugdata_macos_target "10.11")
      set(CMAKE_OSX_ARCHITECTURES "x86_64;" CACHE STRING "" FORCE)
    else()
      set(_plugdata_macos_target "10.15")
      set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
    endif()

    execute_process(COMMAND xcrun --sdk macosx --show-sdk-path
      OUTPUT_VARIABLE _plugdata_macos_sdk OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_plugdata_macos_sdk)
      execute_process(
        COMMAND plutil -extract SupportedTargets.macosx.MinimumDeploymentTarget raw -o -
                "${_plugdata_macos_sdk}/SDKSettings.plist"
        OUTPUT_VARIABLE _plugdata_sdk_min OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    if(_plugdata_sdk_min MATCHES "^[0-9]+(\\.[0-9]+)*$"
       AND _plugdata_macos_target VERSION_LESS _plugdata_sdk_min)
      set(_plugdata_macos_target "${_plugdata_sdk_min}")
    endif()

    set(CMAKE_OSX_DEPLOYMENT_TARGET "${_plugdata_macos_target}"
        CACHE STRING "Minimum macOS deployment version")
  endif()

endif()

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE "Release" CACHE STRING
    "Default build type: Release" FORCE)
endif()

set(HARDENED_RUNTIME_ENABLED YES)
set(HARDENED_RUNTIME_OPTIONS com.apple.security.device.audio-input com.apple.security.device.camera com.apple.security.cs.disable-library-validation  com.apple.security.cs.allow-jit com.apple.security.cs.allow-unsigned-executable-memory)

if("${CMAKE_SYSTEM_NAME}" MATCHES "iOS")
    list(APPEND HARDENED_RUNTIME_OPTIONS com.apple.developer.networking.multicast)
endif()

project(plugdata VERSION 0.9.4 LANGUAGES C CXX)

include(CheckIPOSupported)
check_ipo_supported(RESULT ipo_supported OUTPUT ipo_error)

if (ipo_supported)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION
        $<$<CONFIG:Release>:TRUE>)
endif()

if(QUICK_BUILD)
    set(ENABLE_SFIZZ OFF)
    set(ENABLE_GEM OFF)
    set(ENABLE_FFMPEG OFF)
endif()

if(BSD)
message(STATUS "Disabled sfizz")
message(STATUS "Disabled Gem")
set(ENABLE_GEM OFF)
set(ENABLE_SFIZZ OFF)
endif()

function(get_all_targets var)
    set(targets)
    get_all_targets_recursive(targets ${CMAKE_CURRENT_SOURCE_DIR})
    set(${var} ${targets} PARENT_SCOPE)
endfunction()

macro(get_all_targets_recursive targets dir)
    get_property(subdirectories DIRECTORY ${dir} PROPERTY SUBDIRECTORIES)
    foreach(subdir ${subdirectories})
        get_all_targets_recursive(${targets} ${subdir})
    endforeach()
    get_property(current_targets DIRECTORY ${dir} PROPERTY BUILDSYSTEM_TARGETS)
    list(APPEND ${targets} ${current_targets})
endmacro()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND CMAKE_GENERATOR STREQUAL "Xcode")
    # Include source locations from the static libraries linked into the app and extensions.
    add_compile_options("$<$<CONFIG:Release>:-g>")
endif()

# Get targets before Libraries/
get_all_targets(targets_before)

add_subdirectory(Libraries/ EXCLUDE_FROM_ALL)
if(ENABLE_PERFETTO)
  add_subdirectory(Libraries/melatonin_perfetto EXCLUDE_FROM_ALL)
endif()

get_all_targets(targets_after)
# Find new targets (those added by Libraries subdirectory)
set(library_targets ${targets_after})
if(targets_before)
    list(REMOVE_ITEM library_targets ${targets_before})
endif()

# Group all the folders in the Libraries Cmakelists into a single folder so the IDE project stays clean
foreach(target ${library_targets})
    if(TARGET ${target})
        get_target_property(target_type ${target} TYPE)
        # Only organize actual build targets, skip INTERFACE libraries and utilities
        if(NOT target_type STREQUAL "INTERFACE_LIBRARY")
            set_target_properties(${target} PROPERTIES FOLDER "Libraries")
        endif()
    endif()
endforeach()

set(PLUGDATA_VERSION "0.9.4")
set_directory_properties(PROPERTIES JUCE_COMPANY_NAME "plugdata")
set_directory_properties(PROPERTIES JUCE_COMPANY_COPYRIGHT "plugdata by Timothy Schoen")
set_directory_properties(PROPERTIES JUCE_COMPANY_WEBSITE "plugdata.org")

if(ENABLE_ASAN AND MSVC)
    # AddressSanitizer on MSVC needs the dynamic CRT so one shared ASan runtime
    # (clang_rt.asan_dynamic) serves the whole process. With the static CRT (/MT)
    # every module links its own static ASan runtime; once an instrumented DLL
    # (the VST3 plugin, loaded by the standalone's suite test) is pulled in, the
    # two runtimes fight over the shadow memory and ASan aborts with a spurious
    # "CHECK failed: kCurrentStackFrameMagic" while reporting an in-bounds access.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
else()
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Make sure missing return types will fail compilation with Clang
if (CMAKE_C_COMPILER_ID MATCHES "Clang")
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Werror=return-type")
endif()

if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-ffunction-sections -fdata-sections)
    if(APPLE)
        add_link_options(-Wl,-dead_strip)
    endif()
elseif (CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    add_compile_options(-ffunction-sections -fdata-sections)
    add_link_options(-Wl,--gc-sections)
elseif (MSVC)
    # MSVC equivalent for dead code stripping
    add_link_options(/OPT:REF /OPT:ICF /INCREMENTAL:NO)
endif()

if(MSVC)
  add_compile_options(/MP /wd4244 /wd4311 /wd4003 /wd4047 /wd4477 /wd4068 /wd4133 /wd4311)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/bigobj>")
  add_link_options(/IGNORE:4286 /IGNORE:4217)
else()
  add_compile_options(-Wall -Wstrict-aliasing -Wuninitialized -Wno-conversion -Wno-overloaded-virtual -Wno-sign-compare -Wno-comment -Wno-unknown-pragmas -Wno-unused-result -Wno-attributes)
  add_link_options(-Wno-psabi)
endif()

message(STATUS "Generating GUI struct definitions")
set(PLUGDATA_GENERATED_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Generated)
execute_process(COMMAND ${Python3_EXECUTABLE} generate_all_guis.py ${PLUGDATA_GENERATED_DIRECTORY}/AllGuis.h WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Scripts RESULT_VARIABLE GENERATE_ALLGUIS_RESULT)

if(NOT GENERATE_ALLGUIS_RESULT EQUAL 0)
    message(FATAL_ERROR "Generating AllGuis.h failed with error code ${GENERATE_ALLGUIS_RESULT}")
endif()

message(STATUS "Preparing documentation")
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Resources)
execute_process(COMMAND ${Python3_EXECUTABLE} parse_documentation.py ${CMAKE_CURRENT_BINARY_DIR}/Resources WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Scripts RESULT_VARIABLE PREPARE_DOCUMENTATION_RESULT)

if(NOT PREPARE_DOCUMENTATION_RESULT EQUAL 0)
    message(FATAL_ERROR "Preparing documentation failed with error code ${PREPARE_DOCUMENTATION_RESULT}")
endif()

message(STATUS "Packaging resources")
execute_process(COMMAND ${Python3_EXECUTABLE} package_resources.py ${ENABLE_GEM} ${CMAKE_CURRENT_BINARY_DIR}/Resources WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Scripts RESULT_VARIABLE PACKAGE_RESOURCES_RESULT)

if(NOT PACKAGE_RESOURCES_RESULT EQUAL 0)
    message(FATAL_ERROR "Resource packaging failed with error code ${PACKAGE_RESOURCES_RESULT}")
endif()

if(APPLE)
    set(PLUGDATA_ICON_BIG                   "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icons/plugdata_logo_mac.png")
else()
    set(PLUGDATA_ICON_BIG                   "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icons/plugdata_logo.png")
endif()

set(PLUGDATA_PLUGINS_LOCATION           "${CMAKE_CURRENT_SOURCE_DIR}/Plugins" CACHE PATH "Output directory for the built app and plugins")


set(SOURCES_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/Source)

file(GLOB StandaloneBinarySources
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Extra/GeneralUser_GS.sf3
    )

file(GLOB plugdata_sources
    ${SOURCES_DIRECTORY}/*.h
    ${SOURCES_DIRECTORY}/*.cpp
    ${SOURCES_DIRECTORY}/Utility/*.h
    ${SOURCES_DIRECTORY}/Utility/*.cpp
    ${SOURCES_DIRECTORY}/Tabbar/*.h
    ${SOURCES_DIRECTORY}/Tabbar/*.cpp
    ${SOURCES_DIRECTORY}/Components/*.h
    ${SOURCES_DIRECTORY}/Components/*.cpp
    ${SOURCES_DIRECTORY}/Objects/*.h
    ${SOURCES_DIRECTORY}/Objects/*.cpp
    ${SOURCES_DIRECTORY}/Sidebar/*.h
    ${SOURCES_DIRECTORY}/Sidebar/*.cpp
    ${SOURCES_DIRECTORY}/Dialogs/*.h
    ${SOURCES_DIRECTORY}/Dialogs/*.cpp
    ${SOURCES_DIRECTORY}/Pd/*.cpp
    ${SOURCES_DIRECTORY}/Pd/*.h
    ${SOURCES_DIRECTORY}/Heavy/*.cpp
    ${SOURCES_DIRECTORY}/Heavy/*.h
    ${SOURCES_DIRECTORY}/Standalone/InternalSynth.h
    ${SOURCES_DIRECTORY}/Standalone/InternalSynth.cpp
    ${SOURCES_DIRECTORY}/Standalone/PlugDataApp.h
    ${SOURCES_DIRECTORY}/Standalone/PlugDataWindow.h
)

# Set up testing
if(ENABLE_TESTING)
    file(GLOB plugdata_testing_sources
    ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Tests.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tests/*.h
    )
    list(APPEND plugdata_sources ${plugdata_testing_sources})
endif()

if(APPLE)
  list(APPEND plugdata_sources ${SOURCES_DIRECTORY}/Utility/FileSystemWatcher.mm ${SOURCES_DIRECTORY}/Utility/OSUtils.mm)
endif()

# Get branch name (safe.directory is needed in CI containers, where the checkout has a different owner)
execute_process(
        COMMAND git -c safe.directory=${CMAKE_CURRENT_LIST_DIR} rev-parse --abbrev-ref HEAD
        WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
        OUTPUT_VARIABLE GIT_BRANCH
        OUTPUT_STRIP_TRAILING_WHITESPACE
        )

if(NOT ${GIT_BRANCH} STREQUAL "main")
# Get current git hash if we're not on the main branch (meaning it's a pre-release version)
  execute_process(
          COMMAND git -c safe.directory=${CMAKE_CURRENT_LIST_DIR} log -1 --format=%h
          WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
          OUTPUT_VARIABLE GIT_HASH
          OUTPUT_STRIP_TRAILING_WHITESPACE
          )
endif()

set(JUCE_COMPILE_DEFINITIONS
    JUCE_DONT_DECLARE_PROJECTINFO=1
    JUCE_ALLOW_STATIC_NULL_VARIABLES=0
    JUCE_ENABLE_REPAINT_DEBUGGING=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_REPORT_APP_USAGE=0
    JUCE_LOG_ASSERTIONS=1
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_WEB_BROWSER=0
    JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
    JUCE_USE_COREIMAGE_LOADER=0
    JUCE_SILENCE_XCODE_15_LINKER_WARNING=1
    JUCE_USE_XRENDER=1
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=0
    JUCE_USE_DIRECTWRITE=0
    JUCE_JACK=1
    JUCE_JACK_CLIENT_NAME="plugdata"
)

# Testing will run every help patch, which leads to some asserts due to standard Pd or ELSE patches outputting non-UTF8 text, invalid MIDI sequences, etc.
# So for a better testing experience, we just disable assertions
if(${ENABLE_TESTING})
    list(APPEND JUCE_COMPILE_DEFINITIONS JUCE_DISABLE_ASSERTIONS=1)
    # The standalone hosts plugdata's VST3 to run the suite inside it (Tests/PluginHostTest.h)
    list(APPEND JUCE_COMPILE_DEFINITIONS JUCE_PLUGINHOST_VST3=1)
endif()

if(LINUX)
 list(APPEND JUCE_COMPILE_DEFINITIONS JUCE_ALSA=1)
elseif(UNIX AND NOT APPLE) # BSD
  list(APPEND JUCE_COMPILE_DEFINITIONS)
elseif(MSVC)
  list(APPEND JUCE_COMPILE_DEFINITIONS JUCE_ASIO=1)
endif()

set(PLUGDATA_COMPILE_DEFINITIONS
    PLUGDATA=1
    PLUGDATA_VERSION="${PLUGDATA_VERSION}"
    PLUGDATA_GIT_HASH="${GIT_HASH}"
    PD=1
    ENABLE_TESTING=${ENABLE_TESTING}
    PERFETTO=${ENABLE_PERFETTO}
)
if(ENABLE_SFIZZ)
  list(APPEND PLUGDATA_COMPILE_DEFINITIONS ENABLE_SFIZZ=1)
endif()

if(ENABLE_FFMPEG)
  list(APPEND PLUGDATA_COMPILE_DEFINITIONS ENABLE_FFMPEG=1)
endif()


if(ENABLE_GEM)
  list(APPEND PLUGDATA_COMPILE_DEFINITIONS ENABLE_GEM=1)
  include_directories(${CMAKE_CURRENT_SOURCE_DIR}/Libraries/Gem/src)
endif()

add_library(juce STATIC)
target_compile_definitions(juce
    PUBLIC
        ${JUCE_COMPILE_DEFINITIONS}
    INTERFACE
        $<TARGET_PROPERTY:juce,COMPILE_DEFINITIONS>
    )

if(NOT "${CMAKE_SYSTEM_NAME}" MATCHES "iOS")
target_link_libraries(juce
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_plugin_client
        juce::juce_dsp
        juce::juce_cryptography
        juce::juce_opengl
        juce::juce_animation
        )
else()
target_link_libraries(juce
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_plugin_client
        juce::juce_dsp
        juce::juce_cryptography
        juce::juce_animation
        )
endif()

if(NANOVG_METAL_IMPLEMENTATION)
add_compile_definitions(NANOVG_METAL_IMPLEMENTATION=1)
elseif(NANOVG_GLES_IMPLEMENTATION)
add_compile_definitions(NANOVG_GLES3_IMPLEMENTATION=1 NEEDS_OPENGL_ES=1)
else()
add_compile_definitions(NANOVG_GL3_IMPLEMENTATION=1)
endif()

target_include_directories(juce PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Libraries)

set(libs
  juce
  nanovg
  webpdecoder
  liblzma
  luajit
)

if(UNIX AND NOT APPLE)
    list(APPEND libs curl X11)
endif()

# Fixes BSD compilation
if(BSD)
include_directories(/usr/local/include)
link_directories(/usr/local/lib)
add_compile_definitions(BSD=1)
endif()

list(APPEND PLUGDATA_COMPILE_DEFINITIONS JUCE_MODAL_LOOPS_PERMITTED=1)

list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/pd-lua/luas/luajit/src")
list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/pd-else/Source/Audio/sfont~/")
list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/pure-data/src")
list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/JUCE/modules")
list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/readerwriterqueue/")
list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/concurrentqueue/")
if(ENABLE_PERFETTO)
  list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/_deps/perfetto-src/sdk")
  list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/melatonin_perfetto")
endif()
list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Source/")
list(APPEND PLUGDATA_INCLUDE_DIRECTORY "${PLUGDATA_GENERATED_DIRECTORY}")

add_library(plugdata_core STATIC ${plugdata_sources})
target_compile_definitions(plugdata_core PUBLIC ${PLUGDATA_COMPILE_DEFINITIONS})
target_include_directories(plugdata_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Tests ${CMAKE_CURRENT_SOURCE_DIR}/Libraries/raw-keyboard-input-module ${CMAKE_CURRENT_SOURCE_DIR}/Libraries/pure-data/src ${CMAKE_CURRENT_SOURCE_DIR}/Libraries/pure-data/src ${CMAKE_CURRENT_SOURCE_DIR}/Source ${CMAKE_CURRENT_SOURCE_DIR}/Libraries)
target_link_libraries(plugdata_core PUBLIC ${libs})
target_include_directories(plugdata_core PUBLIC ${PLUGDATA_INCLUDE_DIRECTORY})
include_directories(./Libraries/nanovg/src/)

foreach(core_SOURCE ${plugdata_sources})
		# Get the path of the file relative to the current source directory
		file(RELATIVE_PATH core_SOURCE_relative "${SOURCES_DIRECTORY}" "${core_SOURCE}")

		# Get the relative folder path
		get_filename_component(core_SOURCE_dir "${core_SOURCE_relative}" PATH)

		# Convert forward slashes to backslashes to get source group identifiers
		string(REPLACE "/" "\\" core_SOURCE_group "${core_SOURCE_dir}")

		source_group("${core_SOURCE_group}" FILES "${core_SOURCE}")
endforeach()

if(NOT "${CMAKE_SYSTEM_NAME}" MATCHES "iOS")
set(INSTRUMENT_NAME "plugdata")
juce_add_gui_app(plugdata_standalone
    PRODUCT_NAME                "plugdata"
    VERSION                     ${PLUGDATA_VERSION}
    ICON_BIG                    ${PLUGDATA_ICON_BIG}
    MICROPHONE_PERMISSION_ENABLED TRUE
    CAMERA_PERMISSION_ENABLED   TRUE
    LOCAL_NETWORK_PERMISSION_ENABLED TRUE
    HARDENED_RUNTIME_ENABLED    ${HARDENED_RUNTIME_ENABLED}
    HARDENED_RUNTIME_OPTIONS    ${HARDENED_RUNTIME_OPTIONS}
    DOCUMENT_EXTENSIONS         pd plugdata
    BUNDLE_ID                   com.plugdata.plugdata
    )
else()
set(INSTRUMENT_NAME "plugdata-instrument")
juce_add_plugin(plugdata_standalone
    VERSION                     ${PLUGDATA_VERSION}
    PLUGIN_DESCRIPTION          "A plugin that loads Pure Data patches"
    CUSTOM_XCASSETS_FOLDER      ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icons/plugdata_icon_ios.xcassets
    LAUNCH_STORYBOARD_FILE      ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icons/LaunchScreen.storyboard
    IPHONE_SCREEN_ORIENTATIONS  UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    IPAD_SCREEN_ORIENTATIONS    UIInterfaceOrientationPortrait UIInterfaceOrientationPortraitUpsideDown UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    STATUS_BAR_HIDDEN           TRUE
    MICROPHONE_PERMISSION_ENABLED TRUE
    LOCAL_NETWORK_PERMISSION_ENABLED TRUE
    HARDENED_RUNTIME_ENABLED    ${HARDENED_RUNTIME_ENABLED}
    HARDENED_RUNTIME_OPTIONS    ${HARDENED_RUNTIME_OPTIONS}
    IS_SYNTH                    TRUE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           TRUE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    PLUGIN_MANUFACTURER_CODE    PlDt
    PLUGIN_CODE                 PdIn
    FORMATS                     Standalone
    LV2URI                      https://github.com/timothyschoen/plugdata
    PRODUCT_NAME                "plugdata"
    AU_MAIN_TYPE                kAudioUnitType_MusicDevice
    DOCUMENT_BROWSER_ENABLED    TRUE
    BUNDLE_ID                   com.plugdata.plugdata
    APP_GROUPS_ENABLED          TRUE
    APP_GROUP_IDS               group.com.plugdata.plugdata
    PLIST_TO_MERGE              [[<plist>
                                <dict>
                                    <key>CFBundleIdentifier</key>
                                    <string>com.plugdata.plugdata</string>
                                    <key>LSSupportsOpeningDocumentsInPlace</key>
                                    <true/>
                                    <key>UIFileSharingEnabled</key>
                                    <true/>
                                    <key>CFBundleDocumentTypes</key>
                                    <array>
                                       	<dict>
                                      		<key>CFBundleTypeIconFiles</key>
                                      		<array/>
                                      		<key>CFBundleTypeName</key>
                                      		<string>Pure Data patch</string>
                                      		<key>CFBundleTypeRole</key>
                                      		<string>Editor</string>
                                      		<key>LSHandlerRank</key>
                                      		<string>Owner</string>
                                      		<key>LSItemContentTypes</key>
                                      		<array>
                                     			<string>org.puredata.pd</string>
                                      		</array>
                                       	</dict>
                                        <dict>
                                      		<key>CFBundleTypeIconFiles</key>
                                      		<array/>
                                      		<key>CFBundleTypeName</key>
                                      		<string>plugdata Package</string>
                                      		<key>CFBundleTypeRole</key>
                                      		<string>Editor</string>
                                      		<key>LSHandlerRank</key>
                                      		<string>Owner</string>
                                      		<key>LSItemContentTypes</key>
                                      		<array>
                                     			<string>com.plugdata.plugdata</string>
                                      		</array>
                                       	</dict>
                                    </array>
                                    <key>UTExportedTypeDeclarations</key>
                                   	<array>
                                  		<dict>
                                 			<key>UTTypeConformsTo</key>
                                 			<array>
                                    				<string>public.content</string>
                                    				<string>public.text</string>
                                    				<string>public.plain-text</string>
                                 			</array>
                                 			<key>UTTypeDescription</key>
                                 			<string>Pure Data patch</string>
                                 			<key>UTTypeIconFiles</key>
                                 			<array/>
                                 			<key>UTTypeIdentifier</key>
                                 			<string>org.puredata.pd</string>
                                 			<key>UTTypeTagSpecification</key>
                                 			<dict>
                                    				<key>public.filename-extension</key>
                                    				<array>
                                   					<string>pd</string>
                                   					<string>PD</string>
                                    				</array>
                                    				<key>public.mime-type</key>
                                    				<array>
                                   					<string>text/plain</string>
                                    				</array>
                                 			</dict>
                                  		</dict>
                                        <dict>
                             			<key>UTTypeConformsTo</key>
                             			<array>
                                				<string>public.data</string>
                                				<string>public.archive</string>
                             			</array>
                             			<key>UTTypeDescription</key>
                             			<string>plugdata Package</string>
                             			<key>UTTypeIconFiles</key>
                             			<array/>
                             			<key>UTTypeIdentifier</key>
                             			<string>com.plugdata.plugdata</string>
                             			<key>UTTypeTagSpecification</key>
                             			<dict>
                                				<key>public.filename-extension</key>
                                				<array>
                               					<string>plugdata</string>
                                				</array>
                                				<key>public.mime-type</key>
                                				<string>application/zip</string>
                             			</dict>
                              		</dict>
                                    </array>
                                </dict>
                            </plist>]]
    )

    file(GLOB IOS_LAUNCHSCREEN "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icons/plugdata_launchscreen_ios.png")
    set_source_files_properties(${IOS_LAUNCHSCREEN} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(plugdata_standalone_Standalone PUBLIC ${IOS_LAUNCHSCREEN})
endif()



juce_add_plugin(plugdata
    VERSION                     ${PLUGDATA_VERSION}
    PLUGIN_DESCRIPTION          "Visual audio programming environment"
    ICON_BIG                    ${PLUGDATA_ICON_BIG}
    LOCAL_NETWORK_PERMISSION_ENABLED TRUE
    HARDENED_RUNTIME_ENABLED    ${HARDENED_RUNTIME_ENABLED}
    HARDENED_RUNTIME_OPTIONS    ${HARDENED_RUNTIME_OPTIONS}
    IS_SYNTH                    TRUE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           TRUE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    PLUGIN_MANUFACTURER_CODE    PlDt
    PLUGIN_CODE                 PdIn
    FORMATS                     AU AUv3 VST3 LV2 CLAP AAX
    LV2URI                      https://github.com/timothyschoen/plugdata
    PRODUCT_NAME                ${INSTRUMENT_NAME}
    BUNDLE_ID                   com.plugdata.plugdata.instrument
    PLIST_TO_MERGE              [[<plist>
                                    <dict>
                                        <key>CFBundleIdentifier</key>
                                        <string>com.plugdata.plugdata.instrument</string>
                                    </dict>
                                </plist>]]
    APP_GROUPS_ENABLED          TRUE
    APP_GROUP_IDS               group.com.plugdata.plugdata
    AU_MAIN_TYPE                kAudioUnitType_MusicDevice
    VST3_CATEGORIES             Instrument
    VST2_CATEGORY               kPlugCategSynth)

juce_add_plugin(plugdata_fx
    VERSION                     ${PLUGDATA_VERSION}
    PLUGIN_DESCRIPTION          "Visual audio programming environment"
    ICON_BIG                    ${PLUGDATA_ICON_BIG}
    LOCAL_NETWORK_PERMISSION_ENABLED TRUE
    HARDENED_RUNTIME_ENABLED    ${HARDENED_RUNTIME_ENABLED}
    HARDENED_RUNTIME_OPTIONS    ${HARDENED_RUNTIME_OPTIONS}
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           TRUE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    PLUGIN_MANUFACTURER_CODE    PlDt
    PLUGIN_CODE                 PdFx
    FORMATS                     AU AUv3 VST3 LV2 CLAP AAX
    LV2URI                      https://github.com/timothyschoen/plugdata-fx
    PRODUCT_NAME                "plugdata-fx"
    BUNDLE_ID                   com.plugdata.plugdata.fx
    PLIST_TO_MERGE              [[<plist>
                                    <dict>
                                        <key>CFBundleIdentifier</key>
                                        <string>com.plugdata.plugdata.fx</string>
                                    </dict>
                                </plist>]]
    APP_GROUPS_ENABLED          TRUE
    APP_GROUP_IDS               group.com.plugdata.plugdata
    AU_MAIN_TYPE                kAudioUnitType_MusicEffect
    VST3_CATEGORIES             Fx
    VST2_CATEGORY               kPlugCategEffect)



if(APPLE)
juce_add_plugin(plugdata_midi
    VERSION                     ${PLUGDATA_VERSION}
    ICON_BIG                    ${PLUGDATA_ICON_BIG}
    HARDENED_RUNTIME_ENABLED    ${HARDENED_RUNTIME_ENABLED}
    HARDENED_RUNTIME_OPTIONS    ${HARDENED_RUNTIME_OPTIONS}
    PLUGIN_DESCRIPTION          "Visual audio programming environment"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           TRUE
    IS_MIDI_EFFECT              TRUE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    PLUGIN_MANUFACTURER_CODE    PlDt
    PLUGIN_CODE                 PdMd
    FORMATS                     AU
    PRODUCT_NAME                "plugdata-midi"
    AU_MAIN_TYPE                kAudioUnitType_MIDIProcessor)
endif()

if(${CMAKE_VERSION} VERSION_GREATER_EQUAL "3.21")
  # Silence excessive messaging from juce-clap-extensions
  # Enable verbose flag to see these messages
  if(VERBOSE)
  else()
  set(MESSAGE_QUIET ON)
  endif()
  clap_juce_extensions_plugin(TARGET plugdata
      CLAP_ID "com.timothyschoen.plugdata"
      CLAP_FEATURES "instrument")

  clap_juce_extensions_plugin(TARGET plugdata_fx
      CLAP_ID "com.timothyschoen.plugdata-fx"
      CLAP_FEATURES "audio-effect")

  if(VERBOSE)
  else()
  unset(MESSAGE_QUIET)
  endif()
else()
  message(NOTICE "\n\nWarning: Building CLAP plugins requires at least cmake 3.21, you have ${CMAKE_MAJOR_VERSION}.${CMAKE_MINOR_VERSION}")
  message(NOTICE "CLAP plugin build will be disabed\n\n")
endif()

target_sources(plugdata_standalone PUBLIC ${SOURCES_DIRECTORY}/Standalone/PlugDataMain.cpp ${SOURCES_DIRECTORY}/Utility/Config.cpp)
target_sources(plugdata PUBLIC ${SOURCES_DIRECTORY}/Utility/Config.cpp)
target_sources(plugdata_fx PUBLIC ${SOURCES_DIRECTORY}/Utility/Config.cpp)
if(APPLE)
target_sources(plugdata_midi PUBLIC ${SOURCES_DIRECTORY}/Utility/Config.cpp)
endif()

target_compile_definitions(plugdata_standalone PUBLIC ${PLUGDATA_COMPILE_DEFINITIONS} JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1 PLUGDATA_STANDALONE=1)
target_compile_definitions(plugdata PUBLIC ${PLUGDATA_COMPILE_DEFINITIONS})
target_compile_definitions(plugdata_fx PUBLIC ${PLUGDATA_COMPILE_DEFINITIONS} PLUGDATA_FX=1)

if(APPLE)
target_compile_definitions(plugdata_midi PUBLIC ${PLUGDATA_COMPILE_DEFINITIONS} PLUGDATA_MIDI=1)
endif()

# ObjC class names are shared by the whole process, and hosts can load several plugdata binaries at once, so we need to apply a name suffix for nanovg's ObjC classes
if(NANOVG_METAL_IMPLEMENTATION)
    set(NANOVG_METAL_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/Libraries/nanovg/src/nanovg_mtl.m)
    get_target_property(nanovg_sources nanovg SOURCES)
    list(FILTER nanovg_sources EXCLUDE REGEX "/nanovg_mtl\\.m$")
    set_target_properties(nanovg PROPERTIES SOURCES "${nanovg_sources}")
    set_source_files_properties(${NANOVG_METAL_SOURCE} PROPERTIES COMPILE_OPTIONS -fobjc-arc)

    foreach(shared_target plugdata_standalone plugdata plugdata_fx plugdata_midi)
        if(NOT TARGET ${shared_target})
            continue()
        endif()
        get_target_property(binary_targets ${shared_target} JUCE_ACTIVE_PLUGIN_TARGETS)
        if(NOT binary_targets)
            set(binary_targets ${shared_target})
        endif()
        if(TARGET ${shared_target}_CLAP)
            list(APPEND binary_targets ${shared_target}_CLAP)
        endif()
        foreach(binary_target ${binary_targets})
            target_sources(${binary_target} PRIVATE ${NANOVG_METAL_SOURCE})
            target_compile_definitions(${binary_target} PRIVATE MNVG_CLASS_SUFFIX=${binary_target})
        endforeach()
    endforeach()
endif()

function(copy_binarydata target)
    if(TARGET ${target})
        if(APPLE AND NOT "${target}" MATCHES "_LV2$")
            # On macOS, the resources go into a .lproj folder, because codesign seals files in there as optional.
            # That lets the installer ship the file only once, and restore it into each signed bundle (see package-macOS.sh)
            if("${CMAKE_SYSTEM_NAME}" MATCHES "iOS")
                set(RESOURCES_LOCATION "Resources")
            else()
                set(RESOURCES_LOCATION "Resources/plugdata.lproj")
            endif()
            target_sources(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/BinaryData/plugdata-resources.bin)
            set_source_files_properties(
                ${CMAKE_CURRENT_BINARY_DIR}/BinaryData/plugdata-resources.bin
                PROPERTIES
                MACOSX_PACKAGE_LOCATION "${RESOURCES_LOCATION}"
            )
        else()
            add_custom_command(TARGET ${target} PRE_LINK
                COMMAND ${CMAKE_COMMAND} -E copy
                    ${CMAKE_CURRENT_BINARY_DIR}/BinaryData/plugdata-resources.bin
                    "$<TARGET_FILE_DIR:${target}>/plugdata-resources.bin"
            )
        endif()
    endif()
endfunction()

if("${CMAKE_SYSTEM_NAME}" MATCHES "iOS")
copy_binarydata(plugdata_standalone_Standalone)
else()
copy_binarydata(plugdata_standalone)
copy_binarydata(plugdata_VST3)
copy_binarydata(plugdata_fx_VST3)
copy_binarydata(plugdata_CLAP)
copy_binarydata(plugdata_fx_CLAP)
copy_binarydata(plugdata_LV2)
copy_binarydata(plugdata_fx_LV2)
copy_binarydata(plugdata_AU)
copy_binarydata(plugdata_fx_AU)
copy_binarydata(plugdata_midi_AU)
copy_binarydata(plugdata_AAX)
copy_binarydata(plugdata_fx_AAX)
endif()

# Linux plugins: don't export the symbols of the static libraries we link (LuaJIT, libstdc++, ...), and bind
# our own calls to our own code. Otherwise a host that exports the same names wins: Ardour exports its own
# Lua, so pdlua's Lua calls ended up in Ardour's Lua and crashed the host while loading plugdata
if(UNIX AND NOT APPLE)
    foreach(target plugdata_VST3 plugdata_fx_VST3 plugdata_CLAP plugdata_fx_CLAP plugdata_LV2 plugdata_fx_LV2)
        if(TARGET ${target})
            target_link_options(${target} PRIVATE "LINKER:-Bsymbolic" "LINKER:--exclude-libs,ALL")
        endif()
    endforeach()
endif()

target_include_directories(plugdata_core PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/BinaryData)

target_include_directories(plugdata_standalone PUBLIC ${PLUGDATA_INCLUDE_DIRECTORY})
target_include_directories(plugdata PUBLIC ${PLUGDATA_INCLUDE_DIRECTORY})
target_include_directories(plugdata_fx PUBLIC ${PLUGDATA_INCLUDE_DIRECTORY})

if(APPLE)
target_include_directories(plugdata_midi PUBLIC ${PLUGDATA_INCLUDE_DIRECTORY})
endif()

# Add pd file icons for mac
if(APPLE)
set_target_properties(plugdata_standalone PROPERTIES
  RESOURCE "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icons/pd-file.icns")
endif()

if("${CMAKE_SYSTEM_NAME}" MATCHES "iOS")
    # Keep DWARF in static libraries until dsymutil processes the linked binaries.
    get_all_targets(ios_targets)
    foreach(target IN LISTS ios_targets)
        get_target_property(target_type ${target} TYPE)
        if(target_type STREQUAL "STATIC_LIBRARY")
            set_target_properties(${target} PROPERTIES XCODE_ATTRIBUTE_STRIP_INSTALLED_PRODUCT[variant=Release] NO)
        endif()
    endforeach()

    # Xcode collects archive dSYMs from its build products directory. JUCE overrides
    # CONFIGURATION_BUILD_DIR for each bundle, so the default dSYM path misses the archive.
    set_target_properties(plugdata_standalone_Standalone plugdata_AUv3 plugdata_fx_AUv3 PROPERTIES
        XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT[variant=Release] "dwarf-with-dsym"
        XCODE_ATTRIBUTE_DWARF_DSYM_FOLDER_PATH[variant=Release] "$(BUILD_DIR)/$(CONFIGURATION)$(EFFECTIVE_PLATFORM_NAME)")
    set_property(TARGET plugdata_standalone_Standalone PROPERTY XCODE_EMBED_APP_EXTENSIONS plugdata_AUv3 plugdata_fx_AUv3)
    # iOS requires that the app extensions bundle IDs start the same as the app, but with a suffix appended
    set_target_properties(plugdata_AUv3 PROPERTIES XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.plugdata.plugdata.instrument")
    set_target_properties(plugdata_fx_AUv3 PROPERTIES XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.plugdata.plugdata.fx")
    set_target_properties(plugdata_standalone_Standalone PROPERTIES XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.plugdata.plugdata")
    set_target_properties(plugdata_standalone_Standalone PROPERTIES OUTPUT_NAME "plugdata_standalone_app")
    set_target_properties(plugdata_standalone_Standalone PROPERTIES
        XCODE_EMBED_APP_EXTENSIONS_REMOVE_HEADERS_ON_COPY "YES"
        XCODE_EMBED_APP_EXTENSIONS_CODE_SIGN_ON_COPY "YES"
)
endif()

set_target_properties(plugdata_core PROPERTIES FOLDER "Source")

set_target_properties(plugdata PROPERTIES FOLDER "Plugins/Instrument")
set_target_properties(plugdata_fx PROPERTIES FOLDER "Plugins/Effect")
if(APPLE)
    set_target_properties(plugdata_midi PROPERTIES FOLDER "Plugins/MIDI")
endif()

# Organize JUCE-generated plugin format targets
foreach(format AU AUv3 VST3 LV2 CLAP AAX Standalone All)
    if(TARGET plugdata_${format})
        set_target_properties(plugdata_${format} PROPERTIES FOLDER "Plugins/Instrument")
    endif()
    if(TARGET plugdata_fx_${format})
        set_target_properties(plugdata_fx_${format} PROPERTIES FOLDER "Plugins/Effect")
    endif()
    if(APPLE AND TARGET plugdata_midi_${format})
        set_target_properties(plugdata_midi_${format} PROPERTIES FOLDER "Plugins/MIDI")
    endif()
    if(TARGET plugdata_standalone_${format})
        set_target_properties(plugdata_standalone_${format} PROPERTIES FOLDER "Plugins/Standalone")
    endif()
    if(TARGET plugdata_standalone)
        set_target_properties(plugdata_standalone PROPERTIES FOLDER "Plugins/Standalone")
    endif()
endforeach()

if(TARGET juce)
    set_target_properties(juce PROPERTIES FOLDER "Libraries")
endif()
if(TARGET juce_vst3_helper)
    set_target_properties(juce_vst3_helper PROPERTIES FOLDER "Libraries")
endif()
if(TARGET juce_lv2_helper)
    set_target_properties(juce_lv2_helper PROPERTIES FOLDER "Libraries")
endif()

if(LINUX)
    target_link_libraries(plugdata_standalone PRIVATE plugdata_core pd-src externals "-Wl,-export-dynamic")
    target_link_libraries(plugdata PRIVATE plugdata_core pd-src-multi externals-multi)
    target_link_libraries(plugdata_fx PRIVATE plugdata_core pd-src-multi externals-multi)
elseif(UNIX AND NOT APPLE) # BSD
    target_link_libraries(plugdata_standalone PRIVATE plugdata_core pd-src externals pdlua fluidlite "-Wl,-export-dynamic")
    target_link_libraries(plugdata PRIVATE plugdata_core pd-src-multi externals-multi pdlua fluidlite)
    target_link_libraries(plugdata_fx PRIVATE plugdata_core pd-src-multi externals-multi pdlua fluidlite)
elseif(APPLE)
  if (CMAKE_CXX_COMPILER_VERSION VERSION_GREATER 15.0)
    set(MACOS_COMPAT_LINKER_FLAGS "-Wl,-ld_classic")
  endif()

  # no_compact_unwind is necessary when TSAN is enabled, because otherwise the number of exception personalities exceeds the maximum number
  if(ENABLE_TSAN)
    set(MACOS_LUAJIT_UNWIND_FLAGS "-Wl,-no_compact_unwind")
  else()
    set(MACOS_LUAJIT_UNWIND_FLAGS "")
  endif()

  if(NOT "${CMAKE_SYSTEM_NAME}" MATCHES "iOS")
    set(LINK_CARBON "-framework Carbon")
  endif()
  # macOS externals load the Pd API from the standalone executable.
  target_link_libraries(plugdata_standalone PRIVATE plugdata_core pd-src externals "$<$<PLATFORM_ID:Darwin>:-Wl,-export_dynamic>" ${LINK_CARBON} $<$<NOT:$<CONFIG:Debug>>:${MACOS_COMPAT_LINKER_FLAGS}> ${MACOS_LUAJIT_UNWIND_FLAGS})
  target_link_libraries(plugdata_midi PRIVATE plugdata_core pd-src-multi externals-multi ${LINK_CARBON} $<$<NOT:$<CONFIG:Debug>>:${MACOS_COMPAT_LINKER_FLAGS}> ${MACOS_LUAJIT_UNWIND_FLAGS})
  target_link_libraries(plugdata PRIVATE plugdata_core pd-src-multi externals-multi ${LINK_CARBON} $<$<NOT:$<CONFIG:Debug>>:${MACOS_COMPAT_LINKER_FLAGS}> ${MACOS_LUAJIT_UNWIND_FLAGS})
  target_link_libraries(plugdata_fx PRIVATE plugdata_core pd-src-multi externals-multi ${LINK_CARBON} $<$<NOT:$<CONFIG:Debug>>:${MACOS_COMPAT_LINKER_FLAGS}> ${MACOS_LUAJIT_UNWIND_FLAGS})
else()
  target_link_libraries(plugdata PRIVATE plugdata_core pd-multi)
  target_link_libraries(plugdata_fx PRIVATE plugdata_core pd-multi)
  target_link_libraries(plugdata_standalone PRIVATE plugdata_core pd)
endif()

if(ENABLE_PERFETTO)
  if(MSVC)
    target_compile_options(perfetto
        PUBLIC "/MT$<$<STREQUAL:$<CONFIGURATION>,Debug>:d>"
    )
    set_target_properties(perfetto PROPERTIES CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>$" )
  endif()

  target_link_libraries(plugdata PRIVATE Melatonin::Perfetto)
  target_link_libraries(plugdata_fx PRIVATE Melatonin::Perfetto)
  target_link_libraries(plugdata_standalone PRIVATE Melatonin::Perfetto)
  if(APPLE)
    target_link_libraries(plugdata_midi PRIVATE Melatonin::Perfetto)
  endif()
endif()

if(ENABLE_TESTING AND TARGET plugdata_VST3)
    add_dependencies(plugdata_standalone plugdata_VST3)
    set_property(SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Tests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        PLUGDATA_TEST_VST3="$<GENEX_EVAL:$<TARGET_PROPERTY:plugdata_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
endif()

set_target_properties(plugdata_standalone PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/Standalone)
set_target_properties(plugdata_standalone PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/Standalone)
set_target_properties(plugdata_standalone PROPERTIES BUNDLE_OUTPUT_DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/Standalone)
set_target_properties(plugdata_standalone PROPERTIES BUNDLE_OUTPUT_DIRECTORY_DEBUG ${PLUGDATA_PLUGINS_LOCATION}/Standalone)
set_target_properties(plugdata_standalone PROPERTIES RUNTIME_OUTPUT_DIRECTORY_DEBUG ${PLUGDATA_PLUGINS_LOCATION}/Standalone)
set_target_properties(plugdata_standalone PROPERTIES LIBRARY_OUTPUT_DIRECTORY_DEBUG ${PLUGDATA_PLUGINS_LOCATION}/Standalone)
set_target_properties(plugdata_standalone PROPERTIES BUNDLE_OUTPUT_DIRECTORY_RELEASE ${PLUGDATA_PLUGINS_LOCATION}/Standalone)
set_target_properties(plugdata_standalone PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE ${PLUGDATA_PLUGINS_LOCATION}/Standalone)
set_target_properties(plugdata_standalone PROPERTIES LIBRARY_OUTPUT_DIRECTORY_RELEASE ${PLUGDATA_PLUGINS_LOCATION}/Standalone)

set_target_properties(plugdata PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PLUGDATA_PLUGINS_LOCATION})
set_target_properties(plugdata PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${PLUGDATA_PLUGINS_LOCATION})

set_target_properties(plugdata_fx PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PLUGDATA_PLUGINS_LOCATION})
set_target_properties(plugdata_fx PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${PLUGDATA_PLUGINS_LOCATION})

if(APPLE)
set_target_properties(plugdata_midi PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${PLUGDATA_PLUGINS_LOCATION})
set_target_properties(plugdata_midi PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${PLUGDATA_PLUGINS_LOCATION})
endif()

if(APPLE)
# 2x speedup for standalone debug builds in xcode
set_target_properties(plugdata_standalone PROPERTIES XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH[variant=Debug] "YES")
endif()

if(MSVC)
# Allow deeper message dispatch in the standalone, including ASan builds.
target_link_options(plugdata_standalone PRIVATE "/STACK:8388608")
set_target_properties(pthreadVSE3 pthreadVCE3 PROPERTIES EXCLUDE_FROM_ALL 1 EXCLUDE_FROM_DEFAULT_BUILD 1)
endif()

if(APPLE)
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/VST3/plugdata.vst3 DESTINATION "/Library/Audio/Plug-ins/VST3")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/VST3/plugdata-fx.vst3 DESTINATION "/Library/Audio/Plug-ins/VST3")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/AAX/plugdata.aaxplugin DESTINATION "/Library/Application Support/Avid/Audio/Plug-Ins")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/AAX/plugdata-fx.aaxplugin DESTINATION "/Library/Application Support/Avid/Audio/Plug-Ins")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/LV2/plugdata.lv2 DESTINATION "/Library/Audio/Plug-ins/LV2")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/LV2/plugdata-fx.lv2 DESTINATION "/Library/Audio/Plug-ins/LV2")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/CLAP/plugdata.clap DESTINATION "/Library/Audio/Plug-ins/CLAP")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/CLAP/plugdata-fx.clap DESTINATION "/Library/Audio/Plug-ins/CLAP")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/AU/plugdata.component DESTINATION "/Library/Audio/Plug-ins/Components")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/AU/plugdata-fx.component DESTINATION "/Library/Audio/Plug-ins/Components")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/AU/plugdata-midi.component DESTINATION "/Library/Audio/Plug-ins/Components")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/Standalone/plugdata.app DESTINATION "/Applications")
elseif(WIN32)
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/VST3/plugdata.vst3 DESTINATION "$ENV{PROGRAMFILES}/Common Files/VST3")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/VST3/plugdata-fx.vst3 DESTINATION "$ENV{PROGRAMFILES}/Common Files/VST3")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/AAX/plugdata.aaxplugin DESTINATION "$ENV{PROGRAMFILES}/Common Files/Avid/Audio/Plug-Ins")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/AAX/plugdata-fx.aaxplugin DESTINATION "$ENV{PROGRAMFILES}/Common Files/Avid/Audio/Plug-Ins")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/LV2/plugdata.lv2 DESTINATION "$ENV{PROGRAMFILES}/Common Files/LV2")
  install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/LV2/plugdata-fx.lv2 DESTINATION "$ENV{PROGRAMFILES}/Common Files/LV2")
  install(FILES ${PLUGDATA_PLUGINS_LOCATION}/CLAP/plugdata.clap DESTINATION "$ENV{PROGRAMFILES}/Common Files/CLAP")
  install(FILES ${PLUGDATA_PLUGINS_LOCATION}/CLAP/plugdata-fx.clap DESTINATION "$ENV{PROGRAMFILES}/Common Files/CLAP")
  install(PROGRAMS ${PLUGDATA_PLUGINS_LOCATION}/Standalone/plugdata.exe DESTINATION "$ENV{PROGRAMFILES}/plugdata/")
  install(PROGRAMS ${PLUGDATA_PLUGINS_LOCATION}/Standalone/pd.dll DESTINATION "$ENV{PROGRAMFILES}/plugdata/")
elseif(UNIX AND NOT APPLE) # Linux or BSD
    if(FLATPAK_PLUGIN)
      install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/VST3/plugdata.vst3 DESTINATION extensions/Plugins/vst3)
      install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/VST3/plugdata-fx.vst3 DESTINATION extensions/Plugins/vst3)
      install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/LV2/plugdata.lv2 DESTINATION extensions/Plugins/lv2)
      install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/LV2/plugdata-fx.lv2 DESTINATION extensions/Plugins/lv2)
      install(FILES ${PLUGDATA_PLUGINS_LOCATION}/CLAP/plugdata.clap DESTINATION extensions/Plugins/clap)
      install(FILES ${PLUGDATA_PLUGINS_LOCATION}/CLAP/plugdata-fx.clap DESTINATION extensions/Plugins/clap)
    elseif(FLATPAK_STANDALONE)
      install(FILES ${CMAKE_SOURCE_DIR}/Resources/Icons/plugdata_logo_linux.png DESTINATION share/icons/hicolor/512x512/apps RENAME plugdata.png)
      install(FILES ${CMAKE_SOURCE_DIR}/Resources/Installer/plugdata.desktop DESTINATION share/applications)
      install(PROGRAMS ${PLUGDATA_PLUGINS_LOCATION}/Standalone/plugdata DESTINATION bin)
if(APPLE)
target_include_directories(plugdata_midi PUBLIC ${PLUGDATA_INCLUDE_DIRECTORY})
endif()
    else()
      install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/VST3/plugdata.vst3 DESTINATION "$ENV{HOME}/.vst3")
      install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/VST3/plugdata-fx.vst3 DESTINATION "$ENV{HOME}/.vst3")
      install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/LV2/plugdata.lv2 DESTINATION "$ENV{HOME}/.lv2")
      install(DIRECTORY ${PLUGDATA_PLUGINS_LOCATION}/LV2/plugdata-fx.lv2 DESTINATION "$ENV{HOME}/.lv2")
      install(FILES ${PLUGDATA_PLUGINS_LOCATION}/CLAP/plugdata.clap DESTINATION "$ENV{HOME}/.clap")
      install(FILES ${PLUGDATA_PLUGINS_LOCATION}/CLAP/plugdata-fx.clap DESTINATION "$ENV{HOME}/.clap")
      install(FILES ${CMAKE_SOURCE_DIR}/Resources/Icons/plugdata_logo_linux.png DESTINATION share/icons/hicolor/512x512/apps RENAME plugdata.png)
      install(FILES ${CMAKE_SOURCE_DIR}/Resources/Installer/plugdata.desktop DESTINATION share/applications)
      install(PROGRAMS ${PLUGDATA_PLUGINS_LOCATION}/Standalone/plugdata DESTINATION bin)
    endif()
endif()
