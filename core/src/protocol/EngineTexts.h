#pragma once

// WS-334 (fases 2a1, 2a2 y 2a3, R1 de la revisión de 1a): los textos que el motor publica para que el cliente los
// componga en su idioma (avisos con `Notice::args` y errores con `ErrorInfo::args`) salen de UNA tabla de formas. Cada
// función de este archivo devuelve a la vez `message` (la plantilla en español interpolada con los mismos `args`, como
// respaldo para la CLI, el informe y los clientes antiguos) y `args` (lo que el cliente compone con
// `engine.<canal>.<código>[.<forma>]`). Así los dos lados no pueden separarse: nadie arma `message` ni `args` a mano.
//
// - @thread any menos el de audio: todas las funciones de este archivo son puras sobre una tabla constante (R2 de 3a);
//   nacen en main, en el hilo de dispositivos, en el de sondas o en funciones puras del lector. Nunca en el hilo de
//   audio (arma textos y asigna). Sin estado mutable: vale en main y en el hilo de mensajes de la
//   interfaz. No llama a `i18n::`: la plantilla vive en la tabla
//   y un test (`ws334 engine text forms`) garantiza que coincide con `i18n/engine/es.json` carácter a carácter.
// - Lo que viene de un plugin o del driver (nombre, texto de una excepción) viaja como argumento de texto y no se
//   traduce. Lo que escribe el propio motor (los motivos de una escritura a disco, de una apertura de sesión o del
//   puerto OSC) sí tiene forma: viaja como causa `{"code", "args"}` (`engine.cause.io.*`, `engine.cause.session.*`) o
//   como forma del error (`control.oscPortBusy.inPortBusy`...) y el cliente la compone (2a3).
// - «Sin nombre, sin `args`»: si falta el nombre del plugin, el `message` conserva el texto heredado («Un plugin») y
//   `args` queda vacío. Un canal sin nombre propio cuyo texto heredado es «Canal N» (WS-348) sí lleva `args`: `channel`
//   es la causa `session.label.channel` con `number`, y el cliente la compone en su idioma («Channel 3»). Un nombre que
//   el usuario guardó en la sesión viaja tal cual y no se traduce.
// - Reglas de interpolación (las de `i18n::interpolate`): una sola pasada, `{{` y `}}` son llaves literales, el valor
//   de un argumento no se vuelve a leer, `count == 1` elige la plantilla singular y una causa `{"code", "args"}` se
//   compone antes con su forma de canal `cause` y entra como texto.

#include "backlinedsp/protocol/Messages.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace backlinedsp::engine_texts
{
using json = nlohmann::json;

/// Un texto del motor listo para publicar. `args` vacío = sin forma en los catálogos (el cliente enseña `message`).
struct EngineText
{
    std::string message;
    JsonText args;
};

/// Todas las formas que el motor publica. Añadir una exige una fila en `textForms()` (el tamaño se comprueba al
/// compilar y el orden, en `ws334 engine text forms`).
enum class FormId : std::uint16_t
{
    // --- Avisos (`engine.notice.<código>[.<forma>]`) ---
    ExceptionRecallWhole,
    ExceptionRawText,
    ExceptionStoppedRecall,
    ExceptionKeepsValue,
    ExceptionDefaultValue,
    ExceptionGesture,
    ExceptionHasEditor,
    ExceptionEditor,
    ExceptionEvents,
    PluginLatencyDiffers,
    PluginLoadFailed,
    PluginLoadFailedNoCause,
    PluginNoState,
    PluginNonFinite,
    PluginNotInCatalog,
    PluginNotInCatalogEmpty,
    PluginStateRejected,
    PluginStateRejectedThrew,
    SessionPluginMissing,
    AudioChannelRejected,
    EngineInternalError,
    // --- Causas de una carga fallida (`engine.cause.<código>`) ---
    CauseCreateThrew,
    CauseDuplicate,
    CauseFormatUnavailable,
    CauseNoInstance,
    CauseRejected,
    CauseRejectedThrew,
    CauseUnprepared,
    // --- Errores de órdenes (`engine.error.<código>[.<forma>]`) ---
    RoutingCycle,
    RoutingCycleBusSelf,
    RoutingCycleOutput,
    RoutingNoSidechain,
    RoutingNotLinear,
    BadEndpointNotInChain,
    BadEndpointSourcePreTrim,
    BadEndpointTargetNotAllowed,
    BadEndpointSidechainNotPlugin,
    BadEndpointTapOtherInput,
    BadEndpointNodeNotSum,
    BadEndpointNodeNotSumOfChannel,
    BadEndpointLastConnection,
    BadEndpointNodeHasBranches,
    BadEndpointNotBus,
    BadEndpointAnchorPreTrim,
    BadEndpointAnchorOtherChannel,
    BadEndpointParallelNoInput,
    BadEndpointParallelNeedsPlugin,
    BadEndpointParallelNoPorts,
    ListenOverlapOutput,
    ListenOverlapChannels,
    ListenOverlapChannelsMore,
    ErrorPluginLoadFailed,
    ErrorPluginLoadFailedNoCause,
    ErrorPluginLayoutUnsupported,
    ErrorPluginLayoutUnsupportedNoCause,
    LimitChannels,
    LimitChannelInactive,
    LimitPluginInstances,
    LimitRemoteClients,
    // --- Errores de órdenes, fase 2a2 (`engine.error.<código>[.<forma>]`) ---
    NotFoundChannel,
    NotFoundNode,
    NotFoundNodeInChannel,
    NotFoundSnapshot,
    NotFoundParam,
    NotFoundPlugin,
    NotFoundBlacklist,
    NotFoundEndpointChannel,
    NotFoundEndpointPlugin,
    NotFoundEndpointNodeInChannel,
    NotFoundEndpointNode,
    NotFoundEndpointNotInAnyChain,
    NotFoundConnection,
    ControlInvalidSource,
    ControlNotFoundBinding,
    ControlDeviceNotFound,
    ControlOscPortBusy,
    SessionNothingToRevert,
    SessionReadOnly,
    SessionReadOnlyTargetNewer,
    SessionIoNoPath,
    SessionIoOpenFailed,
    SessionIoSaveFailed,
    SessionIoReportFolder,
    SessionIoReportWrite,
    SessionIoChainWrite,
    SessionIoFileOpenFailed,
    SessionIoNotRfxChain,
    ShowLocked,
    ShowLockedModule,
    BusyScanRunning,
    BusyLoopbackRunning,
    BusyLoopbackNotReady,
    BusyStopping,
    NoEditorNoWindows,
    NoEditorNone,
    NoEditorCreateFailed,
    NoEditorNotOpen,
    NoThumbnail,
    NoThumbnailNoRole,
    InputNotAudible,
    BadMessageListenNoOut,
    BadMessageLatencyBudgetRange,
    // --- Fase 2a3: motivos con forma (`engine.error.*`, `engine.cause.*`, `engine.notice.*`) ---
    ControlOscInPortBusy,
    ControlOscReceiveFailed,
    ControlOscOutputFailed,
    BadMessageSlotRange,
    BadMessageIndexRange,
    BadMessageLoopbackOutputClosed,
    BadMessageLoopbackInputClosed,
    CauseIoCreateFolder,
    CauseIoOpenTemp,
    CauseIoWriteTemp,
    CauseIoFlushTemp,
    CauseIoInterrupted,
    CauseIoBackupFailed,
    CauseIoRenameFailed,
    CauseSessionFileOpen,
    CauseSessionFileRead,
    SessionOpenFailed,
    // --- Fase 3a: estado y dispositivo. Causas (`engine.cause.*`) de los textos libres del estado ---
    CauseDeviceBackendUnavailable,
    CauseDeviceNoneGiven,
    CauseDeviceNoOutput,
    CauseDeviceNoInput,
    CauseDeviceNoChannelInput,
    CauseDeviceNoChannelOutput,
    CauseDeviceCreateFailed,
    CauseDeviceRateUnsupported,
    CauseDeviceBufferInvalid,
    CauseDeviceDriverError,
    CauseDeviceNotListed,
    CauseDeviceStreamStopped,
    CauseDeviceStreamEnded,
    CauseDeviceInternalReopen,
    CauseDeviceInternalLost,
    CauseDeviceInternalReopenUnknown,
    CauseDeviceInternalLostUnknown,
    CauseDeviceNoBackend,
    CauseDeviceNoOpen,
    CauseDeviceNoAnswer,
    CauseDeviceSameDevice,
    CauseDeviceDescribeFailed,
    CauseDeviceDescribeUnknown,
    CauseDeviceNoTypes,
    CauseDeviceNoDescribe,
    CauseDeviceEngineNoDescribe,
    CauseDeviceTimedOut,
    CauseDeviceStuck,
    CauseDeviceOpenThrew,
    CauseDeviceOpenUnknown,
    CauseDeviceBusyOpening,
    CauseAsioNoDriver,
    CauseAsioFaulted,
    CauseAsioLoadFailed,
    CauseAsioInitFailed,
    CauseAsioInitFailedDetail,
    CauseAsioNoChannels,
    CauseAsioNoBuffers,
    CauseAsioReleaseFaulted,
    CauseAsioNotCompiled,
    CauseLoopbackCancelled,
    CauseLoopbackStalled,
    CauseLoopbackDeviceClosed,
    CauseLoopbackChannelClosed,
    CauseControlMidiNotFound,
    CauseControlMidiOpenFailed,
    CauseControlOscInPortBusy,
    CauseControlOscReceiveFailed,
    CauseControlOscOutputFailed,
    CauseControlNoNode,
    CauseControlNoChannel,
    CauseControlNoSnapshots,
    CauseControlInternal,
    // --- Fase 3a: los cuatro campos de texto libre del estado (`engine.status.*`, plantilla `{cause}`) ---
    StatusAudioLastError,
    StatusAudioDeviceError,
    StatusAudioLoopbackError,
    StatusControlLastError,
    // --- Fase 3a: avisos `audio.*` y errores `audio.deviceFailed` ---
    AudioDeviceLost,
    AudioDeviceLostNoReason,
    AudioDeviceRestored,
    AudioDeviceFailed,
    AudioDeviceFailedKeepsPrevious,
    AudioLoopbackNoSignal,
    AudioLoopbackStalled,
    AudioReopening,
    ErrorAudioDeviceFailed,
    ErrorAudioDeviceFailedNoRole,
    ErrorAudioDeviceFailedNoAudio,
    ErrorAudioDeviceFailedNoOpenDevice,
    ErrorAudioDeviceFailedNoDuplex,
    ErrorAudioDeviceFailedTimedOut,
    ChannelListenExpired,
    PluginListenExpired,
    PluginListenExpiredInChannel,
    LicenseOverLimit,
    ListenUnavailableMissingChannels,
    ListenUnavailableOverlap,
    PanicOn,
    PanicOff,
    NetworkLanFailed,
    NetworkLanFailedRestoreFailed,
    NetworkLanFailedNotStarted,
    SessionRecoveryKept,
    SessionOriginalCopyFailed,
    ChannelChainOutGainRetired,
    SoloCleared,
    SoloClearedListenOutputsChanged,
    SoloClearedDeviceChanged,
    EngineModuleUnavailable,
    EngineModuleUnavailableNoId,
    PluginSlowState,
    ThumbnailUnavailable,
    AudioLoopbackMeasured,
    AudioDeviceMissing,
    DataMigrated,
    DataMigrationPartial,
    DataMigrationPartialMore,
    DataMigrationPostponed,
    SessionNewerSchema,
    ErrorInternalCommand,
    StatusAudioDeviceWarning,
    CausePluginFormatCreateFailed,
    CausePluginInvalidVst3Uid,
    CausePluginInvalidAuUid,
    CausePluginEmptyClapUid,
    CausePluginNoPath,
    CausePluginClapBinary,
    CausePluginClapBundle,
    CausePluginClapNoEntry,
    CausePluginClapVersion,
    CausePluginClapEntryInit,
    CausePluginClapNoFactory,
    CausePluginClapUnknownId,
    CausePluginClapPluginInit,
    CauseDeviceCadenceFailed,
    CauseDeviceRestoreFailed,
    CauseDeviceUseSystemNoBackend,
    CauseDeviceUseSystemNoDevice,
    CauseDeviceOutputSubstituted,
    CauseDeviceInputSubstituted,
    CauseDeviceSimulatedBackend,
    CauseDeviceSimulatedOutput,
    CauseDeviceSimulatedInput,
    // --- Fase 4 (c3_rows): avisos `Sn…`, motivos y piezas `Sc…`, estado `Ss…` ---
    SnGainOutOfRangeAbove,
    SnGainOutOfRangeAboveNode,
    SnGainOutOfRangeInvalid,
    SnGainOutOfRangeInvalidNode,
    SnGainOutOfRangeInputNotNumber,
    SnGainOutOfRangeInputRange,
    SnChainOutGainRetired,
    SnChainOutGainRetiredTwo,
    SnChainOutGainRetiredThree,
    SnChainOutGainRetiredMany,
    SnInputGainClamped,
    SnInputGainClampedTwo,
    SnInputGainClampedThree,
    SnInputGainClampedMany,
    SnUnknownChannelKind,
    SnInvalidBusWidth,
    SnBusHasInput,
    SnInvalidBusRole,
    SnUnknownBusRole,
    SnInvalidRoutingOutBus,
    SnInvalidRoutingSends,
    SnInvalidRoutingNodes,
    SnInvalidRoutingRouting,
    SnInvalidRoutingSendTap,
    SnMissingFieldRouting,
    SnInvalidTypeRoutingElement,
    SnInvalidTypeRoutingField,
    SnInvalidIdRouting,
    SnInvalidSendTargetRouting,
    SnInvalidNodeKindRouting,
    SnInvalidEndpointRouting,
    SnInvalidPortRouting,
    SnDuplicateNodeSends,
    SnDuplicateNodeNodes,
    SnDanglingReferenceOutBusSelf,
    SnDanglingReferenceOutBusMissing,
    SnDanglingReferenceOutBusNotBus,
    SnDanglingReferenceSendTap,
    SnDanglingReferenceSendKeyMissing,
    SnDanglingReferenceSendBusMissing,
    SnDanglingReferenceSendNotBus,
    SnDanglingReferenceConnectionPlugin,
    SnDanglingReferenceConnectionChannel,
    SnDanglingReferenceConnectionNode,
    SnDanglingReferenceChainHole,
    SnDanglingReferenceCueSendLevel,
    SnSidechainPortSend,
    SnSidechainPortConnectionNotPlugin,
    SnSidechainPortConnection,
    SnInvalidConnection,
    SnRoutingCycleOutBus,
    SnRoutingCycleSendTap,
    SnPluginStateEncoding,
    SnPluginStateHash,
    SnUnknownScope,
    SnInvalidColor,
    SnUnknownTrigger,
    SnNdAboveNext,
    SnBadLatencyBudget,
    SnBadListen,
    SnInvalidControlNotObject,
    SnInvalidControlMidiDevice,
    SnInvalidControlBindings,
    SnInvalidControlBinding,
    SnInvalidControlDuplicate,
    SnInvalidControlOscNotObject,
    SnInvalidControlOscInPort,
    SnInvalidControlOscOutPort,
    SnForeignDataKeptOne,
    SnForeignDataKeptTwo,
    SnForeignDataKeptThree,
    SnForeignDataKeptOneRouting,
    SnForeignDataKeptTwoRouting,
    SnForeignDataKeptThreeRouting,
    ScInvalidJsonSyntax,
    ScInvalidJsonRoot,
    ScNotASession,
    ScInvalidSchemaVersionMissing,
    ScInvalidSchemaVersionBelowOne,
    ScInvalid,
    ScInvalidType,
    ScMissingField,
    ScOutOfRangeInteger,
    ScOutOfRangeCounter,
    ScOutOfRangePorts,
    ScOutOfRangeSidechainChannels,
    ScOutOfRangeMidiChannel,
    ScOutOfRangeMidiProgram,
    ScInvalidId,
    ScInvalidIdNode,
    ScInvalidIdNodeKey,
    ScInvalidIdParam,
    ScInvalidIdChannel,
    ScInvalidIdPlugin,
    ScUnknownFormat,
    ScDuplicateId,
    ScNoReason,
    ScTypeExpectedObject,
    ScTypeExpectedArray,
    ScTypeExpectedString,
    ScTypeExpectedBoolean,
    ScTypeExpectedNumber,
    ScTypeExpectedInteger,
    ScTypeActualNull,
    ScTypeActualBoolean,
    ScTypeActualNumber,
    ScTypeActualString,
    ScTypeActualArray,
    ScTypeActualObject,
    ScLabelChannel,
    ScLabelChannelNamed,
    ScLabelChannelLower,
    ScLabelChannelLowerNamed,
    ScLabelChannelMissing,
    ScLabelCue,
    ScLabelCueNamed,
    ScLabelPluginNamed,
    ScLabelPluginNamedInChannel,
    ScLabelPluginNamedInChannelNamed,
    ScLabelPluginUnnamed,
    ScLabelPluginUnnamedInChannel,
    ScLabelPluginUnnamedInChannelNamed,
    ScLabelPluginLowerNamed,
    ScLabelPluginLowerNamedInChannel,
    ScLabelPluginLowerNamedInChannelNamed,
    ScLabelPluginLowerUnnamed,
    ScLabelPluginLowerUnnamedInChannel,
    ScLabelPluginLowerUnnamedInChannelNamed,
    ScLabelOfPlugin,
    ScEndpointFromIn,
    ScEndpointFromPre,
    ScEndpointFromTrim,
    ScEndpointFromOtherIn,
    ScEndpointFromOtherInMissing,
    ScEndpointFromPlugin,
    ScEndpointFromPluginMissing,
    ScEndpointFromNode,
    ScEndpointFromOther,
    ScEndpointToIn,
    ScEndpointToPre,
    ScEndpointToTrim,
    ScEndpointToOtherIn,
    ScEndpointToOtherInMissing,
    ScEndpointToPlugin,
    ScEndpointToPluginMissing,
    ScEndpointToNode,
    ScEndpointToOther,
    ScPartSend,
    ScPartNode,
    ScPartConnection,
    ScFieldId,
    ScFieldTo,
    ScFieldFrom,
    ScFieldKind,
    ScFieldPre,
    ScFieldGainDb,
    ScFieldMute,
    ScFieldPort,
    ScFieldOther,
    ScPartFaderLevel,
    ScPartSendLevel,
    ScPartChannelLevel,
    ScPartChannelAmount,
    ScForeignControlAssignments,
    ScForeignRoutingPieces,
    ScForeignOtherSettings,
    ScControlBindingMidi,
    ScControlBindingMidiChannel,
    ScControlBindingMidiBank,
    ScControlBindingMidiChannelBank,
    ScControlBindingIndex,
    ScControlMidiKindPc,
    ScControlMidiKindNote,
    ScControlMidiKindCc,
    ScControlProblemNotBinding,
    ScControlProblemNoId,
    ScControlProblemBadId,
    ScControlProblemNoSource,
    ScControlProblemNoAction,
    ScControlProblemBadAction,
    ScControlProblemNoKind,
    ScControlProblemCue,
    ScControlProblemStep,
    ScControlProblemParam,
    ScControlProblemPlugin,
    ScControlProblemChannel,
    ScControlProblemAction,
    ScControlProblemSource,
    // --- Fase 4 (l3_rows): avisos `Sn…`, motivos y piezas `Sc…`, estado `Ss…` ---
    ScChainExportFreeRouting,
    ScChainExportPluginMissing,
    ScChainExportLv2,
    ScChainExportClap,
    ScChainExportNoState,
    ScChainExportCodec,
    ScChainExportLiveState,
    ScChainImportFreeRouting,
    ScChainImportFormat,
    ScChainParseUnclosed,
    ScChainParseNotAChain,
    ScChainParseBadState,
    ScChainParseUnsupportedBlock,
    ScChainParseNoName,
    ScChainParseBadClassId,
    SsChainWarning,
    ScLoopbackFailed,
    Count
};

/// Una fila de la tabla. `channel` es `notice`, `error`, `cause` o `status` (3a); la clave del catálogo es
/// `engine.<channel>.<code>[.<form>]`. `esOne` (plantilla singular) sólo existe si la forma tiene plural por `count`;
/// en ese caso `es` es la plural (`_other`).
struct TextForm
{
    FormId id;
    std::string_view channel;
    std::string_view code;
    std::string_view form;
    std::string_view es;
    std::string_view esOne;
};

/// La tabla completa, en el orden de `FormId`. @thread any (datos constantes)
[[nodiscard]] std::span<const TextForm> textForms() noexcept;

/// `engine.<channel>.<code>[.<form>]` (sin sufijo de plural).
[[nodiscard]] std::string catalogKey(const TextForm& form);

/// La forma de una fila de la tabla.
[[nodiscard]] const TextForm& formOf(FormId id) noexcept;

/// Interpola la plantilla de `id` con `args` (un objeto JSON plano). `publish = false` devuelve `args` vacío (texto
/// heredado sin forma). `args` publicados = `args` más `"form"` si la forma lo lleva. @thread main
///
/// R4 (revisión de 2a1): sólo para tests de formas. Quien arma un texto del motor llama a la función con tipos de más
/// abajo (que ata cada forma a sus marcadores); `render()` los deja pasar sin comprobar y nada de `src/` la usa.
[[nodiscard]] EngineText render(FormId id, const json& args, bool publish = true);

// --- Causas de una carga fallida --------------------------------------------------------------------------------

/// Fase 4 (enmienda de ADR-0019 §9, M3): un número con decimales viaja como objeto número `{"number": x, "decimals":
/// n}` (más `"sign": "always"` si lleva «+»). `x` sale ya redondeado a `n` decimales (el mismo redondeo que `snprintf`)
/// para que ningún cliente pueda cambiar una cifra. `nullopt` si `x` no es finito, si `|x| >= 1e6` o si `n` no está en
/// 0..3: el texto sale entonces sin `args`. @thread any (función pura)
[[nodiscard]] std::optional<json> decimal(double x, int decimals, bool alwaysSign = false);

/// R4 (revisión de 4ab): los niveles de causas que lleva `args`, contados desde el texto (texto -> causa = 1, texto ->
/// causa -> causa = 2). Un objeto número, un texto o un entero no cuentan. El cliente sólo compone hasta 2: lo que pase
/// de ahí sale como texto en español. Sólo mide la profundidad: no valida los `args` (un objeto sin `code` ni `number`
/// no cuenta aquí como nivel, aunque para `trJson` sea un fallo). @thread any (función pura)
[[nodiscard]] int argsDepth(const json& args);

/// Una causa: `null` = ninguna; un texto = texto de un plugin o de un formato (no se traduce); un objeto
/// `{"code", "args"}` = causa con forma en `engine.cause.*`.
using Cause = json;

[[nodiscard]] Cause causeRejected(int channels, int sampleRate, std::string_view thrown);
[[nodiscard]] Cause causeDuplicate();
[[nodiscard]] Cause causeFormatUnavailable(std::string_view format);
[[nodiscard]] Cause causeCreateThrew(std::string_view what);
[[nodiscard]] Cause causeNoInstance();
[[nodiscard]] Cause causeUnprepared();
[[nodiscard]] Cause causeText(std::string text);

/// 2a3: el motivo de una escritura atómica fallida (`engine.cause.io.*`). `code` es el de
/// `AtomicWriteResult::causeCode` («io.createFolder», «io.openTemp»...); `detail` es el texto del sistema
/// (`std::error_code::message()`) que algunas llevan y NO se traduce. Con un código desconocido o vacío devuelve
/// `causeText(text)`: el texto heredado.
[[nodiscard]] Cause causeIo(std::string_view code, std::string_view detail, std::string_view text);
/// 2a3: `session.fileUnreadable` al abrir una sesión: `form` = «open» (no se pudo abrir) o «read» (error al leer).
[[nodiscard]] Cause causeSessionFile(std::string_view form);

/// El español de una causa (el que va en `message`). Vacío si no hay causa. @thread any (función pura)
[[nodiscard]] std::string causeMessage(const Cause& cause);

// --- Avisos -----------------------------------------------------------------------------------------------------

/// Lo que pasa después de una excepción de plugin (`plugin.exception`). Cada valor fija su forma y, con ella, la
/// operación («al mostrar un valor», «al fijar un parámetro»…): no se pueden combinar mal.
enum class Consequence : std::uint8_t
{
    RecallWhole,      ///< mostrar un valor: el recall se aplicó entero
    RawText,          ///< mostrar un valor: se muestra el valor sin formato
    StoppedRecall,    ///< fijar un parámetro: el recall siguió sin él
    KeepsValue,       ///< fijar un parámetro: conserva su valor
    DefaultValue,     ///< fijar un parámetro: se queda en el valor por defecto
    GestureNotPassed, ///< gesto: no se le comunica
    NoEditor,         ///< decir si tiene editor: se trata como sin editor
    EditorNoSize,     ///< medir el editor: se abrirá sin tamaño guardado
    KeepsPlaying      ///< atender sus avisos: sigue sonando
};

/// `plugin.exception`. Sin nombre: «Un plugin» y sin `args`.
[[nodiscard]] EngineText pluginException(std::string_view name, Consequence consequence);
[[nodiscard]] EngineText pluginLatencyDiffers(std::string_view name, std::int64_t real, std::int64_t expected);
/// `plugin.loadFailed` (aviso). Sin nombre: «un plugin» y sin `args`. Sin causa: forma `noCause`.
[[nodiscard]] EngineText pluginLoadFailed(std::string_view name, const Cause& cause);
[[nodiscard]] EngineText pluginNoState(std::string_view name);
/// Sin nombre: «Un plugin» y sin `args`.
[[nodiscard]] EngineText pluginNonFinite(std::string_view name);
[[nodiscard]] EngineText pluginNotInCatalog(std::string_view name, bool catalogKnown);
/// `thrown` = el texto de la excepción del plugin (forma `threw`).
[[nodiscard]] EngineText pluginStateRejected(std::string_view name, const std::optional<std::string>& thrown);
/// `session.pluginMissing`. Sin nombre: sin `args`.
[[nodiscard]] EngineText sessionPluginMissing(std::string_view name, std::string_view format);
/// `audio.channelRejected`. `ownName` vacío (el canal no tiene nombre propio): el texto dice `fallbackName` («Canal 3»)
/// y `channel` viaja como la causa del número de canal (WS-348; sin `args` si `fallbackName` no es «Canal N»).
[[nodiscard]] EngineText audioChannelRejected(std::string_view ownName, std::string_view fallbackName);
[[nodiscard]] EngineText engineInternalError();

// --- Errores de órdenes -----------------------------------------------------------------------------------------

[[nodiscard]] EngineText routingCycle();
[[nodiscard]] EngineText routingCycleBusSelf();
[[nodiscard]] EngineText routingCycleOutput(std::string_view channel);
[[nodiscard]] EngineText routingNoSidechain(std::string_view node);
[[nodiscard]] EngineText routingNotLinear(std::string_view channel);
[[nodiscard]] EngineText badEndpointNotInChain(std::string_view node, std::string_view channel);
[[nodiscard]] EngineText badEndpointSourcePreTrim();
[[nodiscard]] EngineText badEndpointTargetNotAllowed();
[[nodiscard]] EngineText badEndpointSidechainNotPlugin();
[[nodiscard]] EngineText badEndpointTapOtherInput(std::string_view channel);
[[nodiscard]] EngineText badEndpointNodeNotSum(std::string_view node);
[[nodiscard]] EngineText badEndpointNodeNotSumOfChannel(std::string_view node, std::string_view channel);
[[nodiscard]] EngineText badEndpointLastConnection();
[[nodiscard]] EngineText badEndpointNodeHasBranches(std::string_view node);
[[nodiscard]] EngineText badEndpointNotBus(std::string_view channel);
[[nodiscard]] EngineText badEndpointAnchorPreTrim();
[[nodiscard]] EngineText badEndpointAnchorOtherChannel();
[[nodiscard]] EngineText badEndpointParallelNoInput();
[[nodiscard]] EngineText badEndpointParallelNeedsPlugin();
[[nodiscard]] EngineText badEndpointParallelNoPorts(std::string_view node);
[[nodiscard]] EngineText listenOverlapOutput(int output);
/// `first` = el primer canal con salidas compartidas; `more` = hay otros además.
[[nodiscard]] EngineText listenOverlapChannels(std::string_view first, bool more);
/// `plugin.loadFailed` / `plugin.layoutUnsupported` de una orden. Sin nombre: «un plugin» y sin `args`.
[[nodiscard]] EngineText pluginLoadFailedError(bool layoutUnsupported, std::string_view name, const Cause& cause);
[[nodiscard]] EngineText limitChannels(int max);
[[nodiscard]] EngineText limitChannelInactive(std::string_view channel);
[[nodiscard]] EngineText limitPluginInstances(int max);
[[nodiscard]] EngineText limitRemoteClients(int max);

// --- Errores de órdenes, fase 2a2 -------------------------------------------------------------------------------
// Los ids (`ch2`, `pl1`, `nd3`, `sn4`, `bd5`) van como datos, tal cual los publica el protocolo; lo que viene del
// sistema, del driver o del usuario (rutas, motivos de un error de E/S, el nombre de un dispositivo) viaja como texto y
// no se traduce.

[[nodiscard]] EngineText notFoundChannel(std::string_view channel);
[[nodiscard]] EngineText notFoundNode(std::string_view node);
[[nodiscard]] EngineText notFoundNodeInChannel(std::string_view node, std::string_view channel);
[[nodiscard]] EngineText notFoundSnapshot(std::string_view snapshot);
[[nodiscard]] EngineText notFoundParam(std::string_view node, std::string_view param);
[[nodiscard]] EngineText notFoundPlugin(std::string_view plugin);
[[nodiscard]] EngineText notFoundBlacklist(std::string_view path);
[[nodiscard]] EngineText notFoundEndpointChannel(std::string_view channel);
[[nodiscard]] EngineText notFoundEndpointPlugin(std::string_view node);
[[nodiscard]] EngineText notFoundEndpointNodeInChannel(std::string_view node, std::string_view channel);
[[nodiscard]] EngineText notFoundEndpointNode(std::string_view node);
[[nodiscard]] EngineText notFoundEndpointNotInAnyChain(std::string_view node);
[[nodiscard]] EngineText notFoundConnection(std::string_view from, std::string_view to, std::string_view channel);
[[nodiscard]] EngineText controlInvalidSource();
[[nodiscard]] EngineText controlNotFoundBinding(std::string_view binding);
[[nodiscard]] EngineText controlDeviceNotFound(std::string_view device);
[[nodiscard]] EngineText controlOscPortBusy(int port);
[[nodiscard]] EngineText sessionNothingToRevert();
[[nodiscard]] EngineText sessionReadOnly();
[[nodiscard]] EngineText sessionReadOnlyTargetNewer();
[[nodiscard]] EngineText sessionIoNoPath();
// `reason` (abrir, guardar, informe y cadena): una causa con forma (`causeIo`, `causeSessionFile`) o un texto que no se
// traduce. `sessionIoReportFolder` es siempre texto del sistema.
[[nodiscard]] EngineText sessionIoOpenFailed(const Cause& reason);
[[nodiscard]] EngineText sessionIoSaveFailed(const Cause& reason);
[[nodiscard]] EngineText sessionIoReportFolder(std::string_view reason);
[[nodiscard]] EngineText sessionIoReportWrite(const Cause& reason);
[[nodiscard]] EngineText sessionIoChainWrite(const Cause& reason);
[[nodiscard]] EngineText sessionIoFileOpenFailed(std::string_view path);
[[nodiscard]] EngineText sessionIoNotRfxChain(std::string_view path);
[[nodiscard]] EngineText showLocked();
[[nodiscard]] EngineText showLockedModule(std::string_view command);
[[nodiscard]] EngineText engineBusyScanRunning();
[[nodiscard]] EngineText engineBusyLoopbackRunning();
[[nodiscard]] EngineText engineBusyLoopbackNotReady();
[[nodiscard]] EngineText engineBusyStopping();
[[nodiscard]] EngineText pluginNoEditorNoWindows();
[[nodiscard]] EngineText pluginNoEditorNone(std::string_view node);
[[nodiscard]] EngineText pluginNoEditorCreateFailed(std::string_view node);
[[nodiscard]] EngineText pluginNoEditorNotOpen(std::string_view node);
[[nodiscard]] EngineText pluginNoThumbnail(std::string_view plugin);
[[nodiscard]] EngineText pluginNoThumbnailNoRole();
[[nodiscard]] EngineText badMessageListenNoOut();
[[nodiscard]] EngineText badMessageLatencyBudgetRange();
/// `channel.inputNotAudible`. `ownName` vacío (el canal no tiene nombre propio): el texto dice `fallbackName`
/// («Canal 3») y `channel` viaja como la causa del número de canal (WS-348).
[[nodiscard]] EngineText channelInputNotAudible(std::string_view ownName, std::string_view fallbackName);

// --- Fase 2a3 ---------------------------------------------------------------------------------------------------

/// `control.oscPortBusy`: no abrió el puerto de entrada UDP `port` (¿ocupado?).
[[nodiscard]] EngineText controlOscInPortBusy(int port);
/// `control.oscPortBusy`: el puerto de entrada se abrió pero no arrancó la recepción.
[[nodiscard]] EngineText controlOscReceiveFailed(int port);
/// `control.oscPortBusy`: no abrió la salida a `host:port`; la entrada `inPort` se cerró.
[[nodiscard]] EngineText controlOscOutputFailed(std::string_view host, int port, int inPort);
/// `protocol.badMessage`: `slot` fuera de 0..`max` (carrera con otro cliente que cambió la cadena).
[[nodiscard]] EngineText badMessageSlotRange(std::int64_t max);
/// `protocol.badMessage`: `index` fuera de 0..`max`.
[[nodiscard]] EngineText badMessageIndexRange(std::int64_t max);
/// `protocol.badMessage`: la salida / entrada pedida para el loopback no está abierta (`open` = «1, 2»).
[[nodiscard]] EngineText badMessageLoopbackOutputClosed(int output, std::string_view open);
[[nodiscard]] EngineText badMessageLoopbackInputClosed(int input, std::string_view open);
/// `session.openFailed` (aviso de arranque). `path` = la ruta que no se pudo abrir; `reason` = su causa o su texto.
[[nodiscard]] EngineText sessionOpenFailedNotice(std::string_view path, const Cause& reason);

// --- Fase 3a: estado y dispositivo --------------------------------------------------------------------------------
// Los textos libres del estado (`engine.audio.lastError`, `devices[].error` y `device.error`, `loopback.error`,
// `control.lastError`) y los avisos `audio.*` llevan el motivo como una CAUSA `{"code", "args"}` (`engine.cause.*`). Lo
// que sale del driver, del sistema o de una excepción (`detail`, `exception`, nombres de dispositivo) viaja como dato y
// no se traduce. Un motivo que es texto de un driver (el `openError` de JUCE) no tiene causa: se queda como texto.
// Nada de esto se llama desde el hilo de audio: los motivos nacen en main, en el hilo de dispositivos o en el de
// sondas.

// Dispositivo: abrir, validar y perderse.
[[nodiscard]] Cause causeDeviceBackendUnavailable(std::string_view backend);
[[nodiscard]] Cause causeDeviceNoneGiven();
[[nodiscard]] Cause causeDeviceNoOutput(std::string_view device, std::string_view backend);
[[nodiscard]] Cause causeDeviceNoInput(std::string_view device, std::string_view backend);
/// `input` = el canal pedido es de entrada (si no, de salida); `number` el pedido (desde 1); `available` los que hay.
[[nodiscard]] Cause causeDeviceNoChannel(bool input, int number, int available);
[[nodiscard]] Cause causeDeviceCreateFailed();
[[nodiscard]] Cause causeDeviceRateUnsupported(int rate);
[[nodiscard]] Cause causeDeviceBufferInvalid(int size);
/// `detail` = el texto del driver.
[[nodiscard]] Cause causeDeviceDriverError(std::string_view detail);
[[nodiscard]] Cause causeDeviceNotListed();
[[nodiscard]] Cause causeDeviceStreamStopped();
[[nodiscard]] Cause causeDeviceStreamEnded();
/// Excepción dentro del temporizador del dispositivo; `detail` = el texto de la excepción.
[[nodiscard]] Cause causeDeviceInternal(bool reopening, std::string_view detail);
/// Lo mismo cuando lo que lanzó no era una excepción estándar (`catch (...)`): el «excepción desconocida» es del motor.
[[nodiscard]] Cause causeDeviceInternalUnknown(bool reopening);
[[nodiscard]] Cause causeDeviceNoBackend(std::string_view backend);
[[nodiscard]] Cause causeDeviceNoOpen();
[[nodiscard]] Cause causeDeviceNoAnswer();
// Dispositivo: describirlo (catálogo y sondas).
[[nodiscard]] Cause causeDeviceSameDevice(std::string_view backend, std::string_view input, std::string_view output);
/// `detail` = el texto de la excepción.
[[nodiscard]] Cause causeDeviceDescribeFailed(std::string_view detail);
[[nodiscard]] Cause causeDeviceDescribeUnknown();
[[nodiscard]] Cause causeDeviceNoTypes();
[[nodiscard]] Cause causeDeviceNoDescribe();
[[nodiscard]] Cause causeDeviceEngineNoDescribe();
[[nodiscard]] Cause causeDeviceTimedOut(int ms);
[[nodiscard]] Cause causeDeviceStuck(int ms);
/// Excepción dentro de `AudioEngine::open()`; `detail` = el texto de la excepción.
[[nodiscard]] Cause causeDeviceOpenThrew(std::string_view detail);
[[nodiscard]] Cause causeDeviceOpenUnknown();
/// Se pidió describir un dispositivo mientras el motor abre otro.
[[nodiscard]] Cause causeDeviceBusyOpening();
// ASIO (sonda del registro y del driver). `exception` y `code` son números del sistema, en texto.
[[nodiscard]] Cause causeAsioNoDriver(std::string_view name);
[[nodiscard]] Cause causeAsioFaulted(int stage, std::string_view exception);
[[nodiscard]] Cause causeAsioLoadFailed(std::string_view code);
/// `detail` = el mensaje del driver (puede ir vacío).
[[nodiscard]] Cause causeAsioInitFailed(std::string_view detail);
[[nodiscard]] Cause causeAsioNoChannels(int code);
[[nodiscard]] Cause causeAsioNoBuffers(int code);
[[nodiscard]] Cause causeAsioReleaseFaulted(std::string_view exception);
[[nodiscard]] Cause causeAsioNotCompiled(std::string_view name);
// Medida de latencia (`loopback.error`).
[[nodiscard]] Cause causeLoopbackCancelled();
[[nodiscard]] Cause causeLoopbackStalled();
[[nodiscard]] Cause causeLoopbackDeviceClosed();
[[nodiscard]] Cause causeLoopbackChannelClosed();
// Control (`control.lastError`).
[[nodiscard]] Cause causeControlMidiNotFound(std::string_view device);
[[nodiscard]] Cause causeControlMidiOpenFailed(std::string_view device);
[[nodiscard]] Cause causeControlOscInPortBusy(int port);
[[nodiscard]] Cause causeControlOscReceiveFailed(int port);
[[nodiscard]] Cause causeControlOscOutputFailed(std::string_view host, int port, int inPort);
[[nodiscard]] Cause causeControlNoNode(std::string_view node);
[[nodiscard]] Cause causeControlNoChannel(std::string_view channel);
[[nodiscard]] Cause causeControlNoSnapshots();
/// Una acción de MIDI/OSC lanzó: `command` = el tipo de orden, `origin` = «midi» u «osc», `detail` = la excepción.
[[nodiscard]] Cause causeControlInternal(std::string_view command, std::string_view origin, std::string_view detail);

/// Una causa para guardarla en las estructuras del audio y del control, que sólo llevan texto: el JSON compacto de
/// `{"code", "args"}`; vacío si `cause` es un texto o `null` (un motivo sin forma). @thread any (función pura)
[[nodiscard]] std::string causeToText(const Cause& cause);
/// `{"code", "args"}` de nuevo, desde `causeToText`; `null` si `text` está vacío o no es una causa. @thread any
/// (función pura)
[[nodiscard]] Cause causeFromText(std::string_view text);

/// Los cuatro campos de texto libre del estado (`engine.status.<código>`, plantilla `{cause}`).
enum class StatusField : std::uint8_t
{
    AudioLastError,     ///< `engine.audio.lastError`
    AudioDeviceError,   ///< `devices[].error` y `engine.audio.device.error`
    AudioLoopbackError, ///< `engine.audio.loopback.error`
    ControlLastError    ///< `control.lastError`
};

/// `<campo>Code` y `<campo>Args` del documento de estado: `code` es el del campo y `args` = `{"cause": {…}}`. Con
/// `causeText` vacío (sin forma) devuelve los dos vacíos y el cliente enseña el texto. @thread any (función pura)
struct StatusPublish
{
    std::string code;
    JsonText args;
};
[[nodiscard]] StatusPublish statusPublish(StatusField field, std::string_view causeText);
/// El texto en español de un campo de estado con causa, igual al que se publicó siempre. @thread any (función pura)
[[nodiscard]] std::string statusMessage(std::string_view causeText);
/// Añade `codeKey` y `argsKey` a `object` (un objeto JSON) si `causeText` tiene forma; si no, no toca nada. @thread any
/// (función pura)
void addStatusCause(json& object, const char* codeKey, const char* argsKey, StatusField field,
                    std::string_view causeText);

/// Avisos `audio.*`. `reason` = la causa del último error del dispositivo (o su texto); vacía = sin motivo.
[[nodiscard]] EngineText audioDeviceLost(const Cause& reason);
[[nodiscard]] EngineText audioDeviceRestored();
/// `audio.deviceFailed` sin dispositivo anterior.
[[nodiscard]] EngineText audioDeviceFailed(const Cause& detail);
/// `audio.deviceFailed` con el anterior sonando; `device` = «nombre (backend)».
[[nodiscard]] EngineText audioDeviceFailedKeepsPrevious(const Cause& detail, std::string_view device);
[[nodiscard]] EngineText audioLoopbackNoSignal(int output, int input);
[[nodiscard]] EngineText audioLoopbackStalled();
[[nodiscard]] EngineText audioReopening();
/// `audio.deviceFailed` como error de una orden. `reason` = la causa o el texto del fallo.
[[nodiscard]] EngineText errorAudioDeviceFailed(const Cause& reason);
[[nodiscard]] EngineText errorAudioDeviceFailedNoRole();
[[nodiscard]] EngineText errorAudioDeviceFailedNoAudio();
[[nodiscard]] EngineText errorAudioDeviceFailedNoOpenDevice();
[[nodiscard]] EngineText errorAudioDeviceFailedNoDuplex();
/// La sonda venció: `reason` = la causa de la sonda (su texto o su causa).
[[nodiscard]] EngineText errorAudioDeviceFailedTimedOut(const Cause& reason);

// --- Fase 4 (C2): el resto de avisos, los motivos del cargador de plugins y los de dispositivo
// ------------------------- `args` vacío cuando falta un dato que el cliente tendría que inventar (un canal sin nombre
// propio, un plugin sin nombre): el texto sale en español como siempre. Los ids («ch2», «pl3») y lo que viene del
// sistema, de la biblioteca de red o de un plugin viajan como datos y no se traducen.

/// `channel.listenExpired`. `ownName` vacío: el texto dice `fallbackName` («Canal 3») y `channel` viaja como la causa
/// del número de canal (WS-348).
[[nodiscard]] EngineText channelListenExpired(std::string_view ownName, std::string_view fallbackName);
/// `plugin.listenExpired`. `plugin` vacío = plugin desconocido («Un plugin», sin `args`). Con `inChannel` el plugin
/// está en la cadena de un canal: sin nombre propio (`channelOwnName` vacío) el texto dice `channelShown` («Canal 3») y
/// `channel` viaja como la causa del número de canal (WS-348).
[[nodiscard]] EngineText pluginListenExpired(std::string_view plugin, bool inChannel, std::string_view channelOwnName,
                                             std::string_view channelShown);
[[nodiscard]] EngineText licenseOverLimit(std::size_t channels, std::size_t plugins, std::string_view product,
                                          std::size_t activeChannels, std::size_t activePlugins);
/// `outputs` = números de salida unidos con «, ».
[[nodiscard]] EngineText listenUnavailableMissingChannels(std::string_view outputs);
[[nodiscard]] EngineText listenUnavailableOverlap();
[[nodiscard]] EngineText panicOn();
[[nodiscard]] EngineText panicOff();
/// `network.lanFailed`: `detail` es el texto de la biblioteca de red (no se traduce); `restoreFailed` = tampoco se pudo
/// volver a la escucha anterior.
[[nodiscard]] EngineText networkLanFailed(int port, std::string_view host, std::string_view detail, bool restoreFailed);
[[nodiscard]] EngineText networkLanNotStarted();
[[nodiscard]] EngineText sessionRecoveryKept();
[[nodiscard]] EngineText sessionOriginalCopyFailed(std::string_view file);
/// `channel.chainOutGainRetired`; `ownName` vacío: `fallbackName` («Canal 3») y `channel` como la causa del número.
[[nodiscard]] EngineText channelChainOutGainRetired(std::string_view ownName, std::string_view fallbackName);
/// `solo.cleared`: `reason` = «listenOutputsChanged», «deviceChanged» o cualquier otro (genérico).
[[nodiscard]] EngineText soloCleared(std::string_view reason);
/// `engine.moduleUnavailable`; `id` vacío = «sin id».
[[nodiscard]] EngineText moduleUnavailable(std::string_view id);
[[nodiscard]] EngineText pluginSlowState(std::string_view name, int ms);
/// `thumbnail.unavailable`; `name` vacío = «un plugin» y sin `args`.
[[nodiscard]] EngineText thumbnailUnavailable(std::string_view name);
/// `audio.loopback` medida terminada: la latencia viaja como objeto número de 2 decimales.
[[nodiscard]] EngineText audioLoopbackMeasured(int output, int input, double latencyMs, std::int64_t latencySamples,
                                               int reportedInput, int reportedOutput, int undeclared);
/// `audio.deviceMissing`: `cause` = la causa de un aviso del dispositivo (`warningCause`) o su texto.
[[nodiscard]] EngineText audioDeviceMissing(const Cause& cause);
[[nodiscard]] EngineText dataMigrated();
/// `files` = hasta tres nombres unidos con «, »; `more` = cuántos más hay (0 = ninguno).
[[nodiscard]] EngineText dataMigrationPartial(std::string_view files, std::size_t more);
[[nodiscard]] EngineText dataMigrationPostponed();
[[nodiscard]] EngineText sessionNewerSchema(int schema, int supported);
/// `internal`: una orden lanzó una excepción (el detalle va aparte, en `details`).
[[nodiscard]] EngineText internalCommandError(std::string_view command);

// Cargador de plugins (`plugin.loadFailed` → `{cause}`). Los formatos arman su texto con estas funciones (la frase es
// exactamente la plantilla) y `loaderCause` lo reconoce al guardarlo; un texto ajeno (de JUCE, del sistema o de un
// plugin) sigue siendo texto. `InstantiateCallback` sólo lleva texto: por eso la ida y vuelta es por texto.
[[nodiscard]] std::string loaderFormatCreateFailed();
[[nodiscard]] std::string loaderInvalidVst3Uid();
[[nodiscard]] std::string loaderInvalidAuUid();
[[nodiscard]] std::string loaderEmptyClapUid();
[[nodiscard]] std::string loaderNoPath();
[[nodiscard]] std::string loaderClapBinary(std::string_view detail);
[[nodiscard]] std::string loaderClapBundle();
[[nodiscard]] std::string loaderClapNoEntry();
[[nodiscard]] std::string loaderClapVersion(std::string_view version);
[[nodiscard]] std::string loaderClapEntryInit();
[[nodiscard]] std::string loaderClapNoFactory();
[[nodiscard]] std::string loaderClapUnknownId(std::string_view uid);
[[nodiscard]] std::string loaderClapPluginInit(std::string_view uid);
/// La causa de un texto del cargador: la de su fila si coincide (igualdad exacta, o prefijo y sufijo en las que llevan
/// un marcador); si no, `causeText(text)`. @thread any (función pura)
[[nodiscard]] Cause loaderCause(std::string_view text);

// Dispositivo, fase 4.
/// El driver aceptó el buffer pero no lo cumple. `deliveredPct` = % entregado (1 decimal); con un valor que no cabe en
/// un objeto número, la causa es su texto en español.
[[nodiscard]] Cause causeDeviceCadenceFailed(int size, double deliveredPct);
/// Dos motivos juntos: el del dispositivo nuevo y el de volver al anterior. Cada uno es una causa o un texto.
[[nodiscard]] Cause causeDeviceRestoreFailed(const Cause& cause, const Cause& restoreCause);
[[nodiscard]] Cause causeDeviceUseSystemNoBackend(std::string_view backend, std::string_view systemBackend,
                                                  std::string_view input, std::string_view output);
[[nodiscard]] Cause causeDeviceUseSystemNoDevice(std::string_view device, std::string_view backend,
                                                 std::string_view systemBackend, std::string_view input,
                                                 std::string_view output);
[[nodiscard]] Cause causeDeviceSubstituted(bool input, std::string_view device, std::string_view backend,
                                           std::string_view fallback);
/// El backend simulado: `side` = «backend», «output» o «input». En «backend», `device` es el backend pedido y
/// `backend` se ignora.
[[nodiscard]] Cause causeDeviceSimulated(std::string_view side, std::string_view device, std::string_view backend,
                                         std::string_view fallback);

// --- Fase 4 (C3): el lector de sesión
// --------------------------------------------------------------------------------- Cada incidencia de `parseSession`
// sale de una función de esta sección: devuelve el `message` en español de siempre y los `args` con los que el cliente
// lo recompone (`engine.notice.<código>[.<forma>]`; si la incidencia es un error, `engine.cause.<código>[.<forma>]`).
// Los sujetos («Canal 2 · Guitarra», «Cue 4», «Plugin «Gate» (canal 3)», «un envío», «de la entrada del canal 3») son
// PIEZAS: causas `session.label.*`, `session.endpoint.*`, `session.part.*`... que se componen dentro del texto (dos
// niveles como mucho). Los ids internos y lo que viene del archivo (el `kind`, el color o el papel guardados) son
// datos. Un número que no cabe en un objeto número deja el aviso sin `args`.
// @thread any (funciones puras).

// Piezas. `name`/`channelName` llegan ya recortados por `shownName` (son datos). Sin nombre propio: forma sin nombre.
[[nodiscard]] Cause sessionChannelLabel(std::size_t number, std::string_view name, bool lower = false);
[[nodiscard]] Cause sessionChannelMissing();
[[nodiscard]] Cause sessionCueLabel(std::size_t number, std::string_view name);
/// Sin `name`, «sin nombre ({format})». `channelNumber` 0 = ningún canal lo usa; con `channelName` vacío, sólo el
/// número.
[[nodiscard]] Cause sessionPluginLabel(std::string_view name, std::string_view format, std::size_t channelNumber,
                                       std::string_view channelName, bool lower = false);
/// «del {plugin}» (contracción de «de» + «el plugin»); `pluginLower` es un `sessionPluginLabel(..., true)`.
[[nodiscard]] Cause sessionOfPlugin(const Cause& pluginLower);

/// Un extremo de conexión o una toma con palabras. `piece` = el canal en minúscula (`OtherIn`) o el plugin en minúscula
/// (`Plugin`); en las demás formas se ignora. `to` elige «a»/«al» en lugar de «de»/«del».
enum class EndpointShape : std::uint8_t
{
    In,
    Pre,
    Trim,
    OtherIn,
    OtherInMissing,
    Plugin,
    PluginMissing,
    Node,
    Other
};
[[nodiscard]] Cause sessionEndpoint(bool to, EndpointShape shape, const Cause& piece = {});

enum class SessionPart : std::uint8_t
{
    Send,
    Node,
    Connection
};
[[nodiscard]] Cause sessionPart(SessionPart part);
/// «su destino», «su origen»...; `key` es la clave del archivo («to», «from», «kind», «pre», «gainDb», «mute», «port»,
/// «id»); cualquier otra, «uno de sus datos».
[[nodiscard]] Cause sessionField(std::string_view key);
[[nodiscard]] Cause sessionPartFaderLevel();
[[nodiscard]] Cause sessionPartSendLevel();
/// `channel` = un `sessionChannelLabel` o `sessionChannelMissing`.
[[nodiscard]] Cause sessionPartChannelLevel(const Cause& channel);
/// «Voz (−3,0 dB)»: `channel` es el nombre guardado (o su id), un dato.
[[nodiscard]] Cause sessionChannelAmount(std::string_view channel, double amountDb);
[[nodiscard]] Cause sessionForeignControlAssignments(std::size_t count);
[[nodiscard]] Cause sessionForeignRoutingPieces(std::size_t count);
[[nodiscard]] Cause sessionForeignOtherSettings();
/// Nombres de tipo de `failType`: `expected` = «object», «array», «string», «boolean», «number», «integer»; `actual` =
/// «null», «boolean», «number», «string», «array», «object».
[[nodiscard]] Cause sessionTypeExpected(std::string_view form);
[[nodiscard]] Cause sessionTypeActual(std::string_view form);
/// Etiqueta de una asignación de control: «Asignación MIDI Nota 36 canal 2» (`midiKind` = «pc», «note», «cc»; `channel`
/// 0 = omni; `bank` negativo = sin banco) o «Asignación n.º 3» (`index` = su posición desde 1, si no se lee su origen).
[[nodiscard]] Cause sessionBindingMidi(std::string_view midiKind, int number, int channel, int bank);
[[nodiscard]] Cause sessionBindingIndex(std::size_t index);
/// Los 14 motivos de `classifyBinding`: `form` = «notBinding», «noId», «badId» (con `id`), «noSource», «noAction»,
/// «badAction», «noKind», «cue», «step», «param», «plugin», «channel», «action», «source».
[[nodiscard]] Cause sessionControlProblem(std::string_view form, std::string_view id = {});

// Avisos de ganancia (S1, S2). `where` = etiqueta de canal o de cue; `what` = `sessionPartFaderLevel()`... `node` = el
// id del envío (vacío = sin él).
[[nodiscard]] EngineText sessionGainAbove(const Cause& where, const Cause& what, double savedDb, double maxDb,
                                          double loadedDb, std::string_view node);
[[nodiscard]] EngineText sessionGainInvalid(const Cause& where, const Cause& what, double savedDb, double loadedDb,
                                            std::string_view node);
[[nodiscard]] EngineText sessionGainInputNotNumber(const Cause& where, double loadedDb);
[[nodiscard]] EngineText sessionGainInputRange(const Cause& where, double savedDb, double minDb, double maxDb,
                                               double loadedDb);
/// Un canal con su cantidad (S3 y S4): `channel` es el nombre guardado (o su id), un dato.
struct ChannelAmount
{
    std::string channel;
    double amountDb = 0.0;
};
/// S3 y S4: de 1 a 3 canales con forma; con más, el mismo texto de siempre sin `args`.
[[nodiscard]] EngineText sessionChainOutGainRetired(std::span<const ChannelAmount> channels);
[[nodiscard]] EngineText sessionInputGainClamped(std::span<const ChannelAmount> channels, std::string_view top);

// Avisos de un canal (S5, S6). `data` = el texto guardado (`kind` o `role`) en los dos que lo llevan.
enum class ChannelIssue : std::uint8_t
{
    UnknownKind,
    InvalidBusWidth,
    BusHasInput,
    InvalidBusRole,
    UnknownBusRole,
    InvalidOutBus,
    InvalidSends,
    InvalidNodes,
    InvalidRouting
};
[[nodiscard]] EngineText sessionChannelIssue(ChannelIssue issue, const Cause& channel, std::string_view data = {});
[[nodiscard]] EngineText sessionInvalidSendTap(const Cause& channel, std::string_view tap, std::string_view send);
/// S7: un elemento de ruteo ilegible. `code` = el código del error de lectura («session.missingField»...); `field`
/// = `sessionField(...)` (sólo `missingField` y `invalidType` de un campo); `elementOfList` = el error es del
/// elemento entero (no de un campo). Un código que no se espera: texto sin `args`.
[[nodiscard]] EngineText sessionRoutingElement(std::string_view code, const Cause& channel, const Cause& what,
                                               const Cause& field, bool elementOfList);
[[nodiscard]] EngineText sessionDuplicateNode(bool sends, const Cause& channel, std::string_view ids);

/// S9: referencias que no existen. `subject` = canal (o cue en `CueSendLevel`); `other` = el destino (`OutBusNotBus`,
/// `SendNotBus`) o la toma (`SendTap`); `ids` = ids internos unidos con «, » (sin ellos, el texto sale sin la
/// parte « (…)» y sin `args`).
enum class Dangling : std::uint8_t
{
    OutBusSelf,
    OutBusMissing,
    OutBusNotBus,
    SendTap,
    SendKeyMissing,
    SendBusMissing,
    SendNotBus,
    ConnectionPlugin,
    ConnectionChannel,
    ConnectionNode,
    ChainHole,
    CueSendLevel
};
[[nodiscard]] EngineText sessionDangling(Dangling kind, const Cause& subject, const Cause& other, std::string_view ids);
enum class SidechainProblem : std::uint8_t
{
    Send,
    ConnectionNotPlugin,
    Connection
};
/// `plugin` = un `sessionOfPlugin` (ignorado en `ConnectionNotPlugin`).
[[nodiscard]] EngineText sessionSidechainPort(SidechainProblem kind, const Cause& channel, const Cause& plugin,
                                              std::string_view ids);
[[nodiscard]] EngineText sessionInvalidConnection(const Cause& channel, const Cause& from, const Cause& to);
/// `target` en `outBus`; `from` en la toma. `ids` sólo en la toma (con él vacío, sin la parte « (…)»).
[[nodiscard]] EngineText sessionRoutingCycleOutBus(const Cause& channel, const Cause& target, std::string_view ids);
[[nodiscard]] EngineText sessionRoutingCycleSendTap(const Cause& channel, const Cause& from, std::string_view ids);
[[nodiscard]] EngineText sessionPluginState(bool hashMismatch, const Cause& plugin);
enum class CueIssue : std::uint8_t
{
    UnknownScope,
    InvalidColor,
    UnknownTrigger
};
[[nodiscard]] EngineText sessionCueIssue(CueIssue issue, const Cause& cue, std::string_view color = {});
[[nodiscard]] EngineText sessionNdAboveNext(std::string_view ids);
[[nodiscard]] EngineText sessionBadLatencyBudget();
[[nodiscard]] EngineText sessionBadListen();

/// S16: control externo. `binding` = `sessionBindingMidi`/`sessionBindingIndex`; `problem` = `sessionControlProblem`.
enum class ControlIssue : std::uint8_t
{
    NotObject,
    MidiDevice,
    Bindings,
    Binding,
    Duplicate,
    OscNotObject,
    OscInPort,
    OscOutPort
};
[[nodiscard]] EngineText sessionInvalidControl(ControlIssue issue, const Cause& binding = {}, const Cause& problem = {},
                                               std::string_view id = {});
/// S17: lo que la sesión trae de otra versión. Cada categoría sólo si es mayor que 0.
[[nodiscard]] EngineText sessionForeignDataKept(std::size_t controlAssignments, std::size_t routingPieces,
                                                bool otherSettings);

// Motivos de una sesión que no abre (M1): `args` del motivo (con `form` si lo lleva). `message` es el español de
// siempre.
[[nodiscard]] EngineText sessionInvalidJsonSyntax(std::string_view detail);
[[nodiscard]] EngineText sessionInvalidJsonRoot();
[[nodiscard]] EngineText sessionNotASession();
[[nodiscard]] EngineText sessionInvalidSchemaVersion(bool belowOne);
[[nodiscard]] EngineText sessionInvalidDetail(std::string_view detail);
[[nodiscard]] EngineText sessionInvalidType(std::string_view expectedForm, std::string_view actualForm);
[[nodiscard]] EngineText sessionMissingField(std::string_view field);
enum class OutOfRange : std::uint8_t
{
    Integer,
    Counter,
    Ports,
    SidechainChannels,
    MidiChannel,
    MidiProgram
};
[[nodiscard]] EngineText sessionOutOfRange(OutOfRange which);
enum class IdKind : std::uint8_t
{
    Generic, ///< `example` = el formato esperado («ch1»)
    Node,
    NodeKey,
    Param,
    Channel,
    Plugin
};
[[nodiscard]] EngineText sessionInvalidId(IdKind kind, std::string_view id, std::string_view example = {});
[[nodiscard]] EngineText sessionUnknownFormat(const Cause& plugin, std::string_view format);
[[nodiscard]] EngineText sessionDuplicateId(std::string_view id);
/// La causa de una incidencia que es un motivo: `{"code", "args"}`; `nullopt` si `args` no es un objeto o pasa de un
/// nivel de causas dentro (R4: el cliente compone dos, contados desde el texto). @thread any
[[nodiscard]] std::optional<Cause> sessionIssueCause(std::string_view code, std::string_view argsText);
/// «error desconocido»: una sesión que no abre y de la que no queda ningún motivo.
[[nodiscard]] Cause causeSessionNoReason();

// --- Fase 4 (L3): avisos de las cadenas de Reaper (`chain.exportRfx`, `chain.importRfx`) ----------------------------
// Cada aviso de la lista `warnings` es una causa `engine.cause.chain.*`; el cliente compone cada elemento de
// `warningCauses` con `engine.status.chain.warning` = `{cause}`. `plugin` es el nombre del plugin tal como está en la
// cadena (un dato) o su id; los dos avisos «plugin.noState: …» conservan ese prefijo en español y en inglés.
// @thread any (funciones puras).
[[nodiscard]] Cause causeChainExportFreeRouting(std::string_view channel);
[[nodiscard]] Cause causeChainExportPluginMissing(std::string_view plugin);
[[nodiscard]] Cause causeChainExportLv2(std::string_view plugin);
[[nodiscard]] Cause causeChainExportClap(std::string_view plugin);
[[nodiscard]] Cause causeChainExportNoState(std::string_view plugin);
[[nodiscard]] Cause causeChainExportCodec(std::string_view plugin, std::string_view codec);
[[nodiscard]] Cause causeChainExportLiveState(std::string_view plugin);
[[nodiscard]] Cause causeChainImportFreeRouting(std::string_view channel);
[[nodiscard]] Cause causeChainImportFormat(std::string_view plugin, std::string_view format);
[[nodiscard]] Cause causeChainParseUnclosed();
[[nodiscard]] Cause causeChainParseNotAChain();
[[nodiscard]] Cause causeChainParseBadState(std::string_view plugin);
[[nodiscard]] Cause causeChainParseUnsupportedBlock(std::string_view block);
[[nodiscard]] Cause causeChainParseNoName();
[[nodiscard]] Cause causeChainParseBadClassId(std::string_view plugin);
} // namespace backlinedsp::engine_texts
