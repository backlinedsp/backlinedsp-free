# WS-030: sistema de diseño JUCE. Biblioteca backlinedsp-ui (widgets, tema, LookAndFeel) separada de backlinedsp-core.
# La lógica pura (densidades, tokens, escala del medidor) vive sólo en cabeceras sin JUCE: backlinedsp-ui-logic.
add_library(backlinedsp-ui-logic INTERFACE)
target_include_directories(backlinedsp-ui-logic INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(backlinedsp-ui-logic INTERFACE cxx_std_20)
target_link_libraries(backlinedsp-ui-logic INTERFACE backlinedsp-i18n) # WS-297: DesignText.h toma el separador decimal del idioma

# WS-031: lógica de la vista Rack y motor simulado (sin JUCE; usa el modelo de sesión de backlinedsp-core).
add_library(backlinedsp-rack STATIC
    src/rack/RackLogic.cpp
    src/rack/MockEngine.cpp
    src/rack/SnapshotLogic.cpp # WS-035
    src/rack/SnapshotDiffLogic.cpp # WS-081
    src/rack/IoLogic.cpp # WS-034
    src/rack/ListenLogic.cpp # WS-252 (c)
    src/rack/ChainState.cpp # WS-044
    src/rack/ChainLogic.cpp # WS-044
    src/rack/ChainNodeHelp.cpp # WS-124
    src/rack/EditorLayers.cpp # WS-124
    src/rack/LayerAvoidLogic.cpp # WS-128
    src/rack/PluginLibraryLogic.cpp # WS-033
    src/rack/MockPluginLibrary.cpp # WS-033
    src/rack/PluginScreenLogic.cpp # WS-032
    src/rack/PluginScreenV2Logic.cpp # WS-079
    src/rack/KeyParamsLogic.cpp # WS-074
    src/rack/ThumbnailLogic.cpp # WS-073
    src/rack/StripLayout.cpp # WS-073
    src/rack/ColumnLayout.cpp # WS-143
    src/rack/RackGrid.cpp # WS-075
    src/rack/BankLogic.cpp # WS-225 (a)
    src/rack/OverviewLogic.cpp # WS-225 (b)
    src/rack/StripLogic.cpp # WS-075
    src/rack/PanelSideLogic.cpp # WS-209
    src/rack/StageGainLogic.cpp # WS-211 (c)
    src/rack/FaderGestureLogic.cpp # WS-277 (a)
    src/rack/CardLogic.cpp # WS-073
    src/rack/AppShellLogic.cpp # WS-039 (b)
    src/rack/SessionLogic.cpp # WS-249 (b)
    src/rack/TopBarLayout.cpp # WS-039 (c)
    src/rack/KeyMap.cpp # WS-059
    src/rack/PaletteLogic.cpp # WS-059
    src/rack/QrCode.cpp # WS-037 (b)
    src/rack/PairingLogic.cpp # WS-037 (b)
    src/rack/PanicLogic.cpp # WS-050 (b)
    src/rack/DiagnosticsLogic.cpp # WS-051 (b)
    src/rack/SettingsLogic.cpp # WS-061
    src/rack/LanguageLogic.cpp # WS-344
    src/rack/WindowLogic.cpp # WS-085
    src/rack/RemoveLogic.cpp # WS-090
    src/rack/DragLogic.cpp # WS-076
    src/rack/BarsLogic.cpp # WS-091
    src/rack/NoticeLogic.cpp # WS-223
    src/rack/EngineNotices.cpp # WS-198 (c2)
    src/rack/NoticeCenter.cpp # WS-223 (c), WS-253 (a): la lista de avisos
    src/rack/ReasonLine.cpp # WS-253 (a): la línea de motivo
    src/rack/EngineAlertsLogic.cpp # WS-253 (b): qué hace la interfaz con cada código de aviso del motor
    src/rack/EngineText.cpp # WS-334 (1b): compone el texto de un aviso del motor con su `code` + `args`
    src/rack/IndicatorLogic.cpp # WS-253 (a), ronda 4: el indicador único de cortes y avisos
    src/rack/LoadSummary.cpp # WS-223 (b)
    src/rack/LibraryDrawerLogic.cpp # WS-078
    src/rack/TemplateLogic.cpp # WS-083
    src/rack/EditPanelLogic.cpp # WS-113
    src/rack/ModeNav.cpp # WS-114 (b)
    src/rack/MappingLogic.cpp # WS-114 (d)
    src/rack/ChannelsLogic.cpp # WS-114 (c)
    src/rack/OwnerCouplingLogic.cpp # WS-123 (UI)
    src/rack/HelpLogic.cpp # WS-154
    src/rack/EyeLogic.cpp # WS-155
    src/rack/ModuleLogic.cpp # WS-180 (b)
    src/rack/CutsLogic.cpp # WS-153 (fase c)
    src/rack/ProcessesLogic.cpp # WS-159 (fase b)
    src/rack/DesignLogic.cpp) # WS-072: familia y glifo de plugin
target_link_libraries(backlinedsp-rack PUBLIC backlinedsp-ui-logic backlinedsp-core backlinedsp-i18n PRIVATE nlohmann_json::nlohmann_json) # backlinedsp-i18n: WS-259
if(MSVC)
    target_compile_options(backlinedsp-rack PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(backlinedsp-rack PRIVATE -Wall -Wextra -Wpedantic)
endif()
# fin WS-031

# --- WS-039 (a): IRackSource sobre el protocolo del motor real. Biblioteca aparte de backlinedsp-rack para no cargar al
# mock con red; EngineClient (core/src/protocol) llega por las cabeceras de backlinedsp-core. nlohmann/json sólo en .cpp. ---
add_library(backlinedsp-protocol-source STATIC
    src/rack/StateProjection.cpp
    src/rack/ProtocolRackSource.cpp)
target_link_libraries(backlinedsp-protocol-source PUBLIC backlinedsp-rack PRIVATE nlohmann_json::nlohmann_json)
if(MSVC)
    target_compile_options(backlinedsp-protocol-source PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(backlinedsp-protocol-source PRIVATE -Wall -Wextra -Wpedantic)
endif()
# --- fin WS-039 (a) ---

add_library(backlinedsp-ui STATIC
    src/Theme.cpp
    src/BacklineDSPLookAndFeel.cpp
    src/WsComponent.cpp
    src/WsButton.cpp
    src/StateToggle.cpp
    src/Fader.cpp
    src/LevelMeter.cpp
    src/ValueLabel.cpp
    src/Gallery.cpp
    # WS-072: sistema de diseno v2 (ADR-0010)
    src/FontRegistry.cpp
    src/Icons.cpp
    src/DesignComponent.cpp
    src/IconButton.cpp
    src/StateChip.cpp
    src/BudgetBarView.cpp
    src/MoreCard.cpp
    src/BigMeter.cpp
    src/BigFader.cpp
    src/WheelLatch.cpp # WS-277 (a)
    src/FaderGrip.cpp # WS-277 (b)
    src/PluginCard.cpp
    src/MiniPanel.cpp
    # WS-073: tarjeta y mini-panel con datos reales
    src/ThumbnailCache.cpp
    src/PluginCardView.cpp
    src/LibraryCard.cpp # WS-078
    src/MiniPanelView.cpp
    src/CardZone.cpp
    src/DesignGallery.cpp
    # WS-031
    src/ChainStrip.cpp
    src/ConfirmButton.cpp # WS-036
    src/SnapshotsView.cpp # WS-035
    src/IoView.cpp # WS-034
    src/ListenLevelBar.cpp # WS-252 (c)
    src/ChainView.cpp # WS-044
    src/ChainOutputColumn.cpp # WS-163 (b)
    src/PluginLibraryView.cpp # WS-033
    src/PluginScreen.cpp # WS-032
    src/PanelSideColumns.cpp # WS-209 (b)
    src/HoldButton.cpp # WS-219 (b3)
    src/ChainTabs.cpp # WS-113
    src/MappingView.cpp # WS-114 (d)
    src/MappingPanels.cpp # WS-114 (d), etapa d2
    src/ChannelsView.cpp # WS-114 (c)
    src/FloatingEditors.cpp # WS-113
    src/EditorOwnership.cpp # WS-123 (UI)
    src/AppShell.cpp # WS-039 (b)
    src/AppMenu.cpp # WS-249 (b)
    src/EngineProcess.cpp # WS-039 (b)
    src/EngineExit.cpp # WS-198 (c1)
    src/EngineRestart.cpp # WS-198 (c2)
    src/UiCrashHandler.cpp # WS-198 (c1)
    src/UiRestart.cpp # WS-344
    src/AppRoot.cpp # WS-039 (b)
    src/CloseFlow.cpp # WS-039 (c)
    src/KeyBridge.cpp # WS-059
    src/PanicMenu.cpp # WS-179 (b)
    src/CommandPalette.cpp # WS-059
    src/PairingPanel.cpp # WS-037 (b)
    src/SettingsView.cpp # WS-061
    src/ChannelColumn.cpp
    src/OutputSection.cpp # WS-075
    src/BankBar.cpp # WS-225 (a)
    src/OverviewView.cpp # WS-225 (b)
    src/NoticePanel.cpp # WS-223 (b y c)
    src/TextEntryPanel.cpp # WS-083
    src/HelpTexts.cpp # WS-154
    src/HelpLayer.cpp # WS-154
    src/RackBars.cpp
    src/CutsCounter.cpp # WS-153 (fase c)
    src/SoloIndicator.cpp # WS-252 (c)
    src/CortesPanel.cpp # WS-153 (fase c)
    src/extension/ExtensionRegistry.cpp # WS-190 (b)
    src/extension/ExtensionLayerHost.cpp # WS-353 (c): contenedor de las capas aportadas
    src/RackView.cpp
    src/RackTemplates.cpp # WS-083
    src/RackDemo.cpp)
add_library(backlinedsp::ui ALIAS backlinedsp-ui)

# WS-092: orden Z del editor nativo incrustado (SetWindowPos en Windows; macOS desde WS-242; en Linux, sin efecto)
if(WIN32)
    target_sources(backlinedsp-ui PRIVATE src/platform/EditorWindowSync_win.cpp src/platform/OwnedWindows_win.cpp)
elseif(APPLE)
    # WS-242: orden Z con `orderWindow:relativeTo:` y avisos del sistema; sin ventanas con dueño entre procesos.
    target_sources(backlinedsp-ui PRIVATE src/platform/EditorWindowSync_mac.mm src/platform/OwnedWindows_other.cpp)
    set_source_files_properties(src/platform/EditorWindowSync_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
else()
    target_sources(backlinedsp-ui PRIVATE src/platform/EditorWindowSync_other.cpp src/platform/OwnedWindows_other.cpp)
endif()

# WS-072 (ADR-0010): IBM Plex Sans Regular/SemiBold e IBM Plex Mono SemiBold (OFL 1.1, sin modificar) como recurso binario
# del ejecutable de la UI; el motor (otro proceso) nunca las carga. Licencia en resources/fonts/LICENSE-OFL.txt.
juce_add_binary_data(backlinedsp-ui-fonts
    NAMESPACE BacklineDSPFonts
    HEADER_NAME BacklineDSPFontsData.h
    SOURCES
        resources/fonts/IBMPlexSans-Regular.ttf
        resources/fonts/IBMPlexSans-SemiBold.ttf
        resources/fonts/IBMPlexMono-SemiBold.ttf)
set_target_properties(backlinedsp-ui-fonts PROPERTIES POSITION_INDEPENDENT_CODE ON)

file(GLOB BACKLINEDSP_UI_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/backlinedsp/ui/*.h")
target_sources(backlinedsp-ui PRIVATE ${BACKLINEDSP_UI_HEADERS})
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/include" PREFIX include FILES ${BACKLINEDSP_UI_HEADERS})

target_link_libraries(backlinedsp-ui
    PUBLIC
        backlinedsp-ui-logic
        backlinedsp-rack
        backlinedsp-protocol-source # WS-039 (b): AppRoot conecta ProtocolRackSource
        backlinedsp-juce # WS-023: biblioteca JUCE única (módulos y definiciones); no enlazar juce::* aquí
    PRIVATE
        backlinedsp-ui-fonts # WS-072
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
# WS-251: la sesión de ejemplo de `--rack-demo` (fixture de WS-015) va incrustada en el binario, como las fuentes: así el
# ejecutable no lleva dentro la ruta del equipo de compilación ni depende de un archivo que no existe en el del usuario.
juce_add_binary_data(backlinedsp-ui-demo
    NAMESPACE BacklineDSPDemo
    HEADER_NAME BacklineDSPDemoData.h
    SOURCES
        ${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline)
set_target_properties(backlinedsp-ui-demo PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(backlinedsp-ui PRIVATE backlinedsp-ui-demo)
if(MSVC)
    # WS-033: fuentes UTF-8 sin BOM con tildes en cadenas (juce::String::fromUTF8); sin /utf-8 MSVC usa la página ANSI.
    target_compile_options(backlinedsp-ui PRIVATE /utf-8)
endif()

if(BACKLINEDSP_BUILD_TESTS)
    add_subdirectory(tests)
endif()
