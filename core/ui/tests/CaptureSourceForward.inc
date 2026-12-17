// GENERADO por un script del proyecto (WS-333): no editar a mano.
// 113 métodos de IRackSource y 13 de IPluginLibrarySource reenviados a `inner_`.
// --- IRackSource ---
const RackState& state() const override
{
    return inner_.state();
}
ChannelMeters meters(ChannelId channel) const override
{
    return inner_.meters(channel);
}
std::vector<MeterLevels> outputMeters() const override
{
    return inner_.outputMeters();
}
std::optional<MeterLevels> pluginMeter(PluginId plugin) const override
{
    return inner_.pluginMeter(plugin);
}
std::optional<MeterLevels> listenMeter() const override
{
    return inner_.listenMeter();
}
float cpuPercent() const override
{
    return inner_.cpuPercent();
}
void update(double seconds) override
{
    inner_.update(seconds);
}
void setListener(std::function<void(const RackChange&)> listener) override
{
    inner_.setListener(listener);
}
void setLinkObserver(std::function<void(const LinkEvent&)> observer) override
{
    inner_.setLinkObserver(observer);
}
bool supportsEditorOwner() const noexcept override
{
    return inner_.supportsEditorOwner();
}
CommandResult setBypass(PluginId plugin, bool bypass) override
{
    return inner_.setBypass(plugin, bypass);
}
CommandResult setChainBypass(ChannelId channel, bool bypass) override
{
    return inner_.setChainBypass(channel, bypass);
}
CommandResult setMute(ChannelId channel, bool mute) override
{
    return inner_.setMute(channel, mute);
}
CommandResult setSolo(ChannelId channel, bool solo) override
{
    return inner_.setSolo(channel, solo);
}
CommandResult setListen(const ListenRequest& request) override
{
    return inner_.setListen(request);
}
CommandResult clearListen() override
{
    return inner_.clearListen();
}
CommandResult setTrimDb(ChannelId channel, float gainDb) override
{
    return inner_.setTrimDb(channel, gainDb);
}
CommandResult setInputGainDb(ChannelId channel, float gainDb) override
{
    return inner_.setInputGainDb(channel, gainDb);
}
void setStageMetersWanted(bool wanted) override
{
    inner_.setStageMetersWanted(wanted);
}
CommandResult setInputListen(ChannelId channel, bool on) override
{
    return inner_.setInputListen(channel, on);
}
CommandResult setPluginListen(PluginId plugin, bool on) override
{
    return inner_.setPluginListen(plugin, on);
}
std::uint64_t connectionEpoch() const override
{
    return inner_.connectionEpoch();
}
bool inputListenRefused(ChannelId channel) const override
{
    return inner_.inputListenRefused(channel);
}
CommandResult movePlugin(PluginId plugin, ChannelId destination, int gapIndex) override
{
    return inner_.movePlugin(plugin, destination, gapIndex);
}
CommandResult copyPlugin(PluginId plugin, ChannelId destination, int gapIndex) override
{
    return inner_.copyPlugin(plugin, destination, gapIndex);
}
CommandResult removePlugin(PluginId plugin) override
{
    return inner_.removePlugin(plugin);
}
CommandResult addPlugin(ChannelId channel, const std::string& label) override
{
    return inner_.addPlugin(channel, label);
}
CommandResult addChannel(const std::string& name) override
{
    return inner_.addChannel(name);
}
CommandResult removeChannel(ChannelId channel) override
{
    return inner_.removeChannel(channel);
}
CommandResult renameChannel(ChannelId channel, const std::string& name) override
{
    return inner_.renameChannel(channel, name);
}
CommandResult setChannelColour(ChannelId channel, std::uint32_t argb) override
{
    return inner_.setChannelColour(channel, argb);
}
bool supportsChannelMove() const noexcept override
{
    return inner_.supportsChannelMove();
}
CommandResult moveChannel(ChannelId channel, int index) override
{
    return inner_.moveChannel(channel, index);
}
CommandResult changeDevice(const std::string& deviceName) override
{
    return inner_.changeDevice(deviceName);
}
CommandResult selectAudioDevice(const AudioDeviceInfo& device) override
{
    return inner_.selectAudioDevice(device);
}
CommandResult selectAudioDevices(const AudioDeviceDescription& description) override
{
    return inner_.selectAudioDevices(description);
}
CommandResult setSampleRate(double rate) override
{
    return inner_.setSampleRate(rate);
}
CommandResult setBufferSize(int frames) override
{
    return inner_.setBufferSize(frames);
}
CommandResult setPatchInput(ChannelId channel, int physical, bool assigned) override
{
    return inner_.setPatchInput(channel, physical, assigned);
}
CommandResult setPatchOutput(ChannelId channel, int physical, bool assigned) override
{
    return inner_.setPatchOutput(channel, physical, assigned);
}
CommandResult setChannelPatch(ChannelId channel, bool input, const std::vector<int>& ports) override
{
    return inner_.setChannelPatch(channel, input, ports);
}
CommandResult setChannelOutBus(ChannelId channel, ChannelId bus, const std::optional<std::vector<int>>& ports) override
{
    return inner_.setChannelOutBus(channel, bus, ports);
}
CommandResult addGroupFrom(ChannelId channel, const std::string& name) override
{
    return inner_.addGroupFrom(channel, name);
}
void setPatchRejectedListener(std::function<void(const PatchRejection&)> listener) override
{
    inner_.setPatchRejectedListener(listener);
}
CommandResult resetXruns() override
{
    return inner_.resetXruns();
}
CommandResult requestXrunLog(std::uint64_t sinceSeq) override
{
    return inner_.requestXrunLog(sinceSeq);
}
const CutsLog& cutsLog() const override
{
    return inner_.cutsLog();
}
CommandResult requestProcesses(int top, ProcessSort sort) override
{
    return inner_.requestProcesses(top, sort);
}
const ProcessesSnapshot& processes() const override
{
    return inner_.processes();
}
CommandResult saveDiagnostics(const std::optional<std::string>& path) override
{
    return inner_.saveDiagnostics(path);
}
CommandResult diagnosticsReport() override
{
    return inner_.diagnosticsReport();
}
const DiagnosticsState& diagnostics() const override
{
    return inner_.diagnostics();
}
CommandResult startLoopback() override
{
    return inner_.startLoopback();
}
CommandResult cancelLoopback() override
{
    return inner_.cancelLoopback();
}
CommandResult stepSnapshot(int delta) override
{
    return inner_.stepSnapshot(delta);
}
CommandResult saveSnapshot(const std::string& name) override
{
    return inner_.saveSnapshot(name);
}
CommandResult updateSnapshot(SnapshotId id) override
{
    return inner_.updateSnapshot(id);
}
CommandResult recallSnapshot(SnapshotId id) override
{
    return inner_.recallSnapshot(id);
}
CommandResult renameSnapshot(SnapshotId id, const std::string& name) override
{
    return inner_.renameSnapshot(id, name);
}
CommandResult setSnapshotColour(SnapshotId id, std::uint32_t argb) override
{
    return inner_.setSnapshotColour(id, argb);
}
CommandResult setSnapshotKeyTrigger(SnapshotId id, const std::string& keyTrigger) override
{
    return inner_.setSnapshotKeyTrigger(id, keyTrigger);
}
CommandResult setSnapshotTrigger(SnapshotId id, std::optional<MidiProgramChange> trigger) override
{
    return inner_.setSnapshotTrigger(id, trigger);
}
CommandResult deleteSnapshot(SnapshotId id) override
{
    return inner_.deleteSnapshot(id);
}
CommandResult setShowMode(bool on) override
{
    return inner_.setShowMode(on);
}
ChainState chainState(ChannelId channel) const override
{
    return inner_.chainState(channel);
}
CommandResult connect(ChannelId channel, Endpoint from, Endpoint to, InputPort port) override
{
    return inner_.connect(channel, from, to, port);
}
CommandResult disconnect(ChannelId channel, Endpoint from, Endpoint to, InputPort port) override
{
    return inner_.disconnect(channel, from, to, port);
}
CommandResult addSumNode(ChannelId channel) override
{
    return inner_.addSumNode(channel);
}
CommandResult removeHostNode(ChannelId channel, NodeId node) override
{
    return inner_.removeHostNode(channel, node);
}
CommandResult addSend(ChannelId channel, SendTarget target, bool pre, std::optional<float> gainDb, std::optional<bool> mute) override
{
    return inner_.addSend(channel, target, pre, gainDb, mute);
}
CommandResult setSendTarget(ChannelId channel, NodeId send, SendTarget target) override
{
    return inner_.setSendTarget(channel, send, target);
}
CommandResult setSendTap(ChannelId channel, NodeId send, const SendTap& tap) override
{
    return inner_.setSendTap(channel, send, tap);
}
CommandResult removeSend(ChannelId channel, NodeId send) override
{
    return inner_.removeSend(channel, send);
}
CommandResult setSendLevel(ChannelId channel, NodeId send, float gainDb, bool mute) override
{
    return inner_.setSendLevel(channel, send, gainDb, mute);
}
CommandResult setSendPre(ChannelId channel, NodeId send, bool pre) override
{
    return inner_.setSendPre(channel, send, pre);
}
CommandResult addBus(const std::string& name, int width) override
{
    return inner_.addBus(name, width);
}
CommandResult addBusWithPlugin(const BusWithPluginRequest& request) override
{
    return inner_.addBusWithPlugin(request);
}
CommandResult toLinear(ChannelId channel) override
{
    return inner_.toLinear(channel);
}
CommandResult requestThumbnail(PluginId plugin, int maxWidth) override
{
    return inner_.requestThumbnail(plugin, maxWidth);
}
std::shared_ptr<const ThumbnailPayload> thumbnailPayload(PluginId plugin) const override
{
    return inner_.thumbnailPayload(plugin);
}
CommandResult setParam(ParamAddress address, float normalized) override
{
    return inner_.setParam(address, normalized);
}
CommandResult paramGesture(ParamAddress address, GesturePhase phase) override
{
    return inner_.paramGesture(address, phase);
}
CommandResult openEditor(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus) override
{
    return inner_.openEditor(plugin, placement, focus);
}
CommandResult showEditor(PluginId plugin, const EditorFocus& focus) override
{
    return inner_.showEditor(plugin, focus);
}
CommandResult showEditorAt(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus) override
{
    return inner_.showEditorAt(plugin, placement, focus);
}
CommandResult hideEditor(PluginId plugin) override
{
    return inner_.hideEditor(plugin);
}
CommandResult closeEditor(PluginId plugin) override
{
    return inner_.closeEditor(plugin);
}
CommandResult replacePlugin(PluginId plugin, const PluginRef& with) override
{
    return inner_.replacePlugin(plugin, with);
}
CommandResult refreshMidiDevices() override
{
    return inner_.refreshMidiDevices();
}
CommandResult setMidiDevice(const std::string& id) override
{
    return inner_.setMidiDevice(id);
}
CommandResult learnSnapshot(SnapshotId id) override
{
    return inner_.learnSnapshot(id);
}
CommandResult cancelLearn() override
{
    return inner_.cancelLearn();
}
CommandResult removeSnapshotBinding(SnapshotId id) override
{
    return inner_.removeSnapshotBinding(id);
}
CommandResult setPanic(bool on) override
{
    return inner_.setPanic(on);
}
CommandResult learnPanic() override
{
    return inner_.learnPanic();
}
CommandResult removePanicBinding() override
{
    return inner_.removePanicBinding();
}
CommandResult learnBinding(const ControlAction& action, const std::string& label, std::optional<std::uint32_t> replaceBinding) override
{
    return inner_.learnBinding(action, label, replaceBinding);
}
CommandResult addBinding(const MidiSource& source, const ControlAction& action, const std::string& label) override
{
    return inner_.addBinding(source, action, label);
}
CommandResult updateBinding(std::uint32_t bindingId, const std::optional<MidiSource>& source, const std::optional<ControlAction>& action, const std::optional<std::string>& label) override
{
    return inner_.updateBinding(bindingId, source, action, label);
}
CommandResult removeBinding(std::uint32_t bindingId) override
{
    return inner_.removeBinding(bindingId);
}
CommandResult exportChain(ChannelId channel, const std::string& path, bool includeState) override
{
    return inner_.exportChain(channel, path, includeState);
}
CommandResult importChain(ChannelId channel, const std::string& path) override
{
    return inner_.importChain(channel, path);
}
const ChainTransferResult& chainTransfer() const override
{
    return inner_.chainTransfer();
}
CommandResult setLatencyBudgetMs(float ms) override
{
    return inner_.setLatencyBudgetMs(ms);
}
CommandResult newSession() override
{
    return inner_.newSession();
}
CommandResult loadSession(const std::string& path) override
{
    return inner_.loadSession(path);
}
CommandResult saveSession(const std::string& path) override
{
    return inner_.saveSession(path);
}
CommandResult saveSessionAs(const std::string& path) override
{
    return inner_.saveSessionAs(path);
}
CommandResult revertSession() override
{
    return inner_.revertSession();
}
CommandResult removeRecentSession(const std::string& path) override
{
    return inner_.removeRecentSession(path);
}
CommandResult clearRecentSessions() override
{
    return inner_.clearRecentSessions();
}
const EngineModules& engineModules() const override
{
    return inner_.engineModules();
}
CommandResult sendExtensionCommand(std::string type, std::string jsonData, std::function<void(const ExtensionReply&)> onReply) override
{
    return inner_.sendExtensionCommand(type, jsonData, onReply);
}
// --- IPluginLibrarySource ---
const std::vector<PluginDescription>& catalog() const override
{
    return inner_.catalog();
}
const ScannerState& scanner() const override
{
    return inner_.scanner();
}
std::vector<BlacklistEntry> blacklist() const override
{
    return inner_.blacklist();
}
CommandResult startScan(bool rescanAll) override
{
    return inner_.startScan(rescanAll);
}
void setExtraScanPaths(std::vector<std::string> paths) override
{
    inner_.setExtraScanPaths(paths);
}
CommandResult cancelScan() override
{
    return inner_.cancelScan();
}
CommandResult unblacklist(const std::string& path) override
{
    return inner_.unblacklist(path);
}
CommandResult addPlugin(ChannelId channel, const PluginRef& plugin, int gapIndex) override
{
    return inner_.addPlugin(channel, plugin, gapIndex);
}
CommandResult addPluginPlaced(ChannelId channel, const PluginRef& plugin, const PluginPlace& place) override
{
    return inner_.addPluginPlaced(channel, plugin, place);
}
std::uint64_t catalogThumbnailRevision(const PluginRef& plugin) const override
{
    return inner_.catalogThumbnailRevision(plugin);
}
CommandResult requestCatalogThumbnail(const PluginRef& plugin, int maxWidth) override
{
    return inner_.requestCatalogThumbnail(plugin, maxWidth);
}
std::shared_ptr<const ThumbnailPayload> catalogThumbnail(const PluginRef& plugin) const override
{
    return inner_.catalogThumbnail(plugin);
}
void setLibraryListener(std::function<void()> listener) override
{
    inner_.setLibraryListener(listener);
}
