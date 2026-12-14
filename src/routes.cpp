#include "routes.hpp"

#include <util/config-file.h>

#include <QDockWidget>
#include <QComboBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QMetaObject>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <type_traits>
#include <utility>
#include <vector>

namespace sceneroute {
namespace {

constexpr char dockId[] = "sceneroute.routes";
constexpr char storageName[] = "SceneRoute";
constexpr int storageVersion = 1;
constexpr int streamVideoColumn = 1;
constexpr int recordVideoColumn = 2;
constexpr int streamAudioColumn = 1;
constexpr int firstTrackColumn = 2;
constexpr int trackCount = 6;
constexpr int monitorColumn = firstTrackColumn + trackCount;
constexpr uint32_t trackMask = (1u << trackCount) - 1;
constexpr std::array sourceSignals = {"source_create", "source_remove", "source_rename", "channel_change"};
constexpr std::array sceneSignals = {"item_add", "item_remove", "reorder"};
constexpr int pathRole = Qt::UserRole + 1;

using Data = std::unique_ptr<obs_data_t, decltype(&obs_data_release)>;
using DataArray = std::unique_ptr<obs_data_array_t, decltype(&obs_data_array_release)>;
using Source = std::unique_ptr<obs_source_t, decltype(&obs_source_release)>;

bool isContainer(obs_source_t *source)
{
	return obs_source_is_scene(source) || obs_source_is_group(source);
}

obs_scene_t *asScene(obs_source_t *source)
{
	return obs_source_is_group(source) ? obs_group_from_source(source) : obs_scene_from_source(source);
}

QString ui(const char *en, const char *ru)
{
	const char *locale = obs_get_locale();
	return QString::fromUtf8(locale && std::strncmp(locale, "ru", 2) == 0 ? ru : en);
}

Route defaults(obs_source_t *source)
{
	Route route;
	route.recordVideo = isContainer(source);
	return route;
}

uint32_t nativeStreamMask()
{
	config_t *profile = obs_frontend_get_profile_config();
	const char *mode = profile ? config_get_string(profile, "Output", "Mode") : nullptr;
	if (!mode || _stricmp(mode, "Advanced") != 0)
		return 1;

	const auto track = config_get_int(profile, "AdvOut", "TrackIndex");
	return track >= 1 && track <= trackCount ? 1u << (track - 1) : 1;
}

QTreeWidget *makeTable(const QStringList &headers)
{
	auto *table = new QTreeWidget;
	table->setHeaderLabels(headers);
	table->setRootIsDecorated(true);
	table->setUniformRowHeights(true);
	table->setAlternatingRowColors(true);
	table->header()->setStretchLastSection(false);
	table->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	for (int column = 1; column < headers.size(); ++column)
		table->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
	return table;
}

QTreeWidgetItem *addRow(QTreeWidget &table, QTreeWidgetItem *parent, const QByteArray &uuid,
                       const QString &name, const QByteArray &path, bool checkable)
{
	auto *row = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(&table);
	row->setText(0, name);
	row->setToolTip(0, name);
	row->setData(0, Qt::UserRole, uuid);
	row->setData(0, pathRole, path);
	row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
		      (checkable ? Qt::ItemIsUserCheckable : Qt::NoItemFlags));
	return row;
}

void setCheck(QTreeWidgetItem &row, int column, bool checked)
{
	row.setCheckState(column, checked ? Qt::Checked : Qt::Unchecked);
}

struct TreeState {
	bool first = true;
	int scroll = 0;
	std::map<QByteArray, bool> expanded;
};

TreeState treeState(QTreeWidget &tree)
{
	TreeState state;
	state.first = tree.topLevelItemCount() == 0;
	state.scroll = tree.verticalScrollBar()->value();
	for (QTreeWidgetItemIterator it(&tree); *it; ++it) {
		if ((*it)->childCount())
			state.expanded.emplace((*it)->data(0, pathRole).toByteArray(), (*it)->isExpanded());
	}
	return state;
}

void restoreTree(QTreeWidget &tree, const TreeState &state)
{
	for (QTreeWidgetItemIterator it(&tree); *it; ++it) {
		const auto found = state.expanded.find((*it)->data(0, pathRole).toByteArray());
		(*it)->setExpanded(found == state.expanded.end() ? state.first && !(*it)->parent() : found->second);
	}
	tree.verticalScrollBar()->setValue(state.scroll);
}

} // namespace

Routes::Routes(std::function<void()> onChanged) : onChanged_(std::move(onChanged)) {}

Routes::~Routes()
{
	disconnectSignals();
	if (!exiting_ && registered_) {
		obs_frontend_remove_save_callback(saveCallback, this);
		obs_frontend_remove_event_callback(frontendEvent, this);
		if (dock_)
			obs_frontend_remove_dock(dockId);
	}
}

bool Routes::attach()
{
	if (dock_)
		return true;

	const QString source = ui("Scene or source", "Сцена или источник");
	const QString stream = ui("Stream", "Эфир");
	const QString record = ui("Record", "Запись");
	const QString videoTab = ui("Video", "Видео");
	const QString audioTab = ui("Audio", "Звук");

	auto dock = std::make_unique<QTabWidget>();
	video_ = makeTable({source, stream, record});
	video_->setObjectName(QStringLiteral("sceneroute.video"));
	video_->headerItem()->setToolTip(recordVideoColumn, ui("Route video from a source or the entire scene",
					       "Направить видео источника или всей сцены в запись"));
	auto *videoPage = new QWidget;
	auto *videoLayout = new QVBoxLayout(videoPage);
	videoLayout->setContentsMargins(5, 5, 5, 5);
	auto *sceneSelectors = new QFormLayout;
	streamSceneBox_ = new QComboBox;
	recordSceneBox_ = new QComboBox;
	streamSceneBox_->setObjectName(QStringLiteral("sceneroute.streamScene"));
	recordSceneBox_->setObjectName(QStringLiteral("sceneroute.recordScene"));
	const auto streamLabel = ui("Stream scene", "Сцена эфира");
	const auto recordLabel = ui("Recording scene", "Сцена записи");
	streamSceneBox_->setAccessibleName(streamLabel);
	recordSceneBox_->setAccessibleName(recordLabel);
	sceneSelectors->addRow(streamLabel, streamSceneBox_);
	sceneSelectors->addRow(recordLabel, recordSceneBox_);
	sceneSelectors->setRowWrapPolicy(QFormLayout::WrapLongRows);
	videoLayout->addLayout(sceneSelectors);
	videoLayout->addWidget(video_);
	dock->addTab(videoPage, videoTab);

	QStringList audioHeaders = {source, stream};
	for (int track = 1; track <= trackCount; ++track)
		audioHeaders.push_back(QString::number(track));
	audioHeaders.push_back(ui("Headphones", "В наушники"));
	audio_ = makeTable(audioHeaders);
	audio_->setObjectName(QStringLiteral("sceneroute.audio"));
	for (int column = firstTrackColumn; column < monitorColumn; ++column) {
		audio_->headerItem()->setToolTip(column,
			ui("Recording track %1", "Дорожка записи %1").arg(column - firstTrackColumn + 1));
	}
	audio_->headerItem()->setToolTip(monitorColumn,
		ui("Play through OBS's monitoring device", "Слушать через устройство мониторинга OBS"));
	dock->addTab(audio_, audioTab);

	if (!obs_frontend_add_dock_by_id(dockId, storageName, dock.get())) {
		video_ = nullptr;
		audio_ = nullptr;
		return false;
	}

	dock_ = dock.release();
	if (auto *host = qobject_cast<QDockWidget *>(dock_->parentWidget()))
		host->setFloating(false);
	connect(video_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
		edit(item, column, false);
	});
	connect(audio_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
		edit(item, column, true);
	});
	connect(streamSceneBox_, &QComboBox::activated, this, [this] { chooseScene(false); });
	connect(recordSceneBox_, &QComboBox::activated, this, [this] { chooseScene(true); });
	connect(dock_, &QTabWidget::currentChanged, this, [this] { queueRefresh(); });

	obs_frontend_add_save_callback(saveCallback, this);
	obs_frontend_add_event_callback(frontendEvent, this);
	registered_ = true;
	signals_ = obs_get_signal_handler();
	for (const char *signal : sourceSignals)
		signal_handler_connect(signals_, signal, sourceChanged, this);
	queueRefresh();
	return true;
}

Route Routes::get(obs_source_t *source) const
{
	const char *uuid = source ? obs_source_get_uuid(source) : nullptr;
	if (uuid) {
		std::shared_lock lock(mutex_);
		const auto found = routes_.find(uuid);
		if (found != routes_.end())
			return found->second;
	}
	return defaults(source);
}

OBSSourceAutoRelease Routes::selectedScene(bool recording) const
{
	std::string uuid;
	{
		std::shared_lock lock(mutex_);
		uuid = recording ? recordScene_ : streamScene_;
	}
	OBSSourceAutoRelease source = uuid.empty() ? nullptr : obs_get_source_by_uuid(uuid.c_str());
	if (!source || obs_source_removed(source) || !obs_source_is_scene(source) || obs_source_is_group(source))
		return nullptr;
	return source;
}

void Routes::saveCallback(obs_data_t *settings, bool saving, void *data)
{
	auto &self = *static_cast<Routes *>(data);
	if (saving) {
		Data stored(obs_data_create(), obs_data_release);
		DataArray rows(obs_data_array_create(), obs_data_array_release);
		{
			std::shared_lock lock(self.mutex_);
			for (const auto &[uuid, route] : self.routes_) {
				Data row(obs_data_create(), obs_data_release);
				obs_data_set_string(row.get(), "uuid", uuid.c_str());
				obs_data_set_bool(row.get(), "stream_video", route.streamVideo);
				obs_data_set_bool(row.get(), "record_video", route.recordVideo);
				if (route.recordWhole)
					obs_data_set_bool(row.get(), "record_whole", true);
				obs_data_set_bool(row.get(), "record_excluded", route.recordExcluded);
				obs_data_set_int(row.get(), "recording_tracks", route.recordingTracks);
				if (route.streamAudioConfigured)
					obs_data_set_bool(row.get(), "stream_audio", route.streamAudio);
				if (route.monitorConfigured)
					obs_data_set_bool(row.get(), "monitor", route.monitor);
				obs_data_array_push_back(rows.get(), row.get());
			}
			obs_data_set_string(stored.get(), "stream_scene", self.streamScene_.c_str());
			obs_data_set_string(stored.get(), "record_scene", self.recordScene_.c_str());
		}
		obs_data_set_int(stored.get(), "version", storageVersion);
		obs_data_set_array(stored.get(), "routes", rows.get());
		obs_data_set_obj(settings, storageName, stored.get());
		return;
	}

	decltype(self.routes_) loaded;
	std::string streamScene;
	std::string recordScene;
	Data stored(obs_data_get_obj(settings, storageName), obs_data_release);
	if (stored && obs_data_get_int(stored.get(), "version") == storageVersion) {
		streamScene = obs_data_get_string(stored.get(), "stream_scene");
		recordScene = obs_data_get_string(stored.get(), "record_scene");
		DataArray rows(obs_data_get_array(stored.get(), "routes"), obs_data_array_release);
		const size_t count = obs_data_array_count(rows.get());
		for (size_t index = 0; index < count; ++index) {
			Data row(obs_data_array_item(rows.get(), index), obs_data_release);
			const char *uuid = obs_data_get_string(row.get(), "uuid");
			if (!uuid || !*uuid)
				continue;

			Route route;
			obs_data_set_default_bool(row.get(), "stream_video", true);
			route.streamVideo = obs_data_get_bool(row.get(), "stream_video");
			route.recordVideo = obs_data_get_bool(row.get(), "record_video");
			route.recordWhole = obs_data_get_bool(row.get(), "record_whole");
			route.recordExcluded = obs_data_has_user_value(row.get(), "record_excluded")
				? obs_data_get_bool(row.get(), "record_excluded")
				: obs_data_has_user_value(row.get(), "record_video") && !route.recordVideo;
			const long long tracks = obs_data_get_int(row.get(), "recording_tracks");
			if (tracks >= 0 && tracks <= trackMask)
				route.recordingTracks = static_cast<uint32_t>(tracks);
			route.streamAudioConfigured = obs_data_has_user_value(row.get(), "stream_audio");
			route.streamAudio = !route.streamAudioConfigured || obs_data_get_bool(row.get(), "stream_audio");
			route.monitorConfigured = obs_data_has_user_value(row.get(), "monitor");
			route.monitor = obs_data_get_bool(row.get(), "monitor");
			route.audioConfigured = route.streamAudioConfigured || route.monitorConfigured || route.recordingTracks != 0;
			loaded.insert_or_assign(uuid, route);
		}
	}
	{
		std::unique_lock lock(self.mutex_);
		self.routes_ = std::move(loaded);
		self.streamScene_ = std::move(streamScene);
		self.recordScene_ = std::move(recordScene);
	}
	self.loading_ = false;
	self.queueRefresh();
}

void Routes::frontendEvent(obs_frontend_event event, void *data)
{
	auto &self = *static_cast<Routes *>(data);
	switch (event) {
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP: {
		self.loading_ = true;
		self.watchScenes({});
		std::unique_lock lock(self.mutex_);
		self.routes_.clear();
		self.streamScene_.clear();
		self.recordScene_.clear();
		break;
	}
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		self.loading_ = false;
		self.queueRefresh();
		break;
	case OBS_FRONTEND_EVENT_PROFILE_CHANGED:
	case OBS_FRONTEND_EVENT_SCENE_LIST_CHANGED:
		self.queueRefresh();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		self.exiting_ = true;
		self.disconnectSignals();
		break;
	default:
		break;
	}
}

void Routes::sourceChanged(void *data, calldata_t *)
{
	static_cast<Routes *>(data)->queueRefresh();
}

void Routes::disconnectSignals()
{
	watchScenes({});
	if (signals_) {
		for (const char *signal : sourceSignals)
			signal_handler_disconnect(signals_, signal, sourceChanged, this);
		signals_ = nullptr;
	}
}

void Routes::queueRefresh()
{
	if (refreshQueued_.exchange(true))
		return;
	QMetaObject::invokeMethod(this, [this] {
		refreshQueued_ = false;
		if (!dock_ || loading_ || exiting_)
			return;
		refresh();
	}, Qt::QueuedConnection);
}

void Routes::refresh()
{
	struct Node {
		OBSSource source;
		QByteArray path;
		std::vector<Node> children;
	};
	std::vector<Node> roots;
	std::vector<OBSSource> sceneSources;
	std::set<obs_source_t *> visited;
	const auto visit = [&](const auto &self, Node &node, unsigned depth) -> void {
		visited.insert(node.source.Get());
		auto *scene = asScene(node.source);
		if (!scene || depth >= 64)
			return;
		sceneSources.push_back(node.source);
		struct EnumContext {
			const std::remove_reference_t<decltype(self)> &visit;
			Node &parent;
			unsigned depth;
		} context{self, node, depth};
		obs_scene_enum_items(scene, [](obs_scene_t *, obs_sceneitem_t *item, void *opaque) {
			auto &ctx = *static_cast<EnumContext *>(opaque);
			auto *child = obs_sceneitem_get_source(item);
			if (!child || obs_source_removed(child))
				return true;
			auto &next = ctx.parent.children.emplace_back(Node{
				OBSSource(child), ctx.parent.path + '/' + QByteArray::number(obs_sceneitem_get_id(item)), {}});
			ctx.visit(ctx.visit, next, ctx.depth + 1);
			return true;
		}, &context);
	};
	obs_frontend_source_list frontendScenes{};
	obs_frontend_get_scenes(&frontendScenes);
	for (size_t index = 0; index < frontendScenes.sources.num; ++index) {
		auto *source = frontendScenes.sources.array[index];
		auto &root = roots.emplace_back(Node{OBSSource(source), QByteArray(obs_source_get_uuid(source)), {}});
		visit(visit, root, 0);
	}
	obs_frontend_source_list_free(&frontendScenes);
	watchScenes(sceneSources);

	std::vector<OBSSource> globalAudio;
	for (uint32_t channel = 1; channel < MAX_CHANNELS; ++channel) {
		OBSSourceAutoRelease source = obs_get_output_source(channel);
		if (source && (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) &&
		    std::ranges::none_of(globalAudio, [&](const OBSSource &entry) { return entry.Get() == source.Get(); })) {
			visited.insert(source.Get());
			globalAudio.emplace_back(source.Get());
		}
	}
	std::vector<OBSSource> unused;
	std::pair extras{&visited, &unused};
	obs_enum_sources([](void *opaque, obs_source_t *source) {
		const auto &ctx = *static_cast<decltype(extras) *>(opaque);
		if (!ctx.first->contains(source) && !obs_source_removed(source) &&
		    obs_source_get_type(source) == OBS_SOURCE_TYPE_INPUT)
			ctx.second->emplace_back(source);
		return true;
	}, &extras);

	const QSignalBlocker videoSignals(video_);
	const QSignalBlocker audioSignals(audio_);
	const auto videoState = treeState(*video_);
	const auto audioState = treeState(*audio_);
	video_->clear();
	audio_->clear();

	const uint32_t streamMask = nativeStreamMask();
	const auto addAudio = [&](const Node &node, QTreeWidgetItem *parent) {
		auto *source = node.source.Get();
		auto *row = addRow(*audio_, parent, obs_source_get_uuid(source), QString::fromUtf8(obs_source_get_name(source)),
				   node.path, true);
		const auto route = get(source);
		setCheck(*row, streamAudioColumn, route.streamAudioConfigured ? route.streamAudio :
			 (obs_source_get_audio_mixers(source) & streamMask) != 0);
		for (int track = 0; track < trackCount; ++track)
			setCheck(*row, firstTrackColumn + track, (route.recordingTracks & (1u << track)) != 0);
		setCheck(*row, monitorColumn, route.monitorConfigured ? route.monitor :
			 obs_source_get_monitoring_enabled(source));
	};

	const auto addBranch = [&](const auto &self, const Node &node, QTreeWidgetItem *videoParent,
				   QTreeWidgetItem *audioParent, bool parentStream, bool parentRecord,
				   bool inheritedRecord) -> void {
		auto *source = node.source.Get();
		const auto name = QString::fromUtf8(obs_source_get_name(source));
		const QByteArray uuid = obs_source_get_uuid(source);
		const auto flags = obs_source_get_output_flags(source);
		const auto route = get(source);
		const bool container = isContainer(source);
		const bool stream = parentStream && route.streamVideo;
		const bool record = parentRecord && route.recordsVideo(inheritedRecord);
		auto *videoRow = (flags & OBS_SOURCE_VIDEO) ?
			addRow(*video_, videoParent, uuid, name, node.path, true) : nullptr;
		auto *audioRow = container ?
			addRow(*audio_, audioParent, uuid, name, node.path, false) : nullptr;
		if (flags & OBS_SOURCE_AUDIO)
			addAudio(node, audioParent);
		for (const auto &child : node.children)
			self(self, child, videoRow, audioRow, stream, record, inheritedRecord || route.recordWhole);
		if (videoRow) {
			setCheck(*videoRow, streamVideoColumn, stream);
			setCheck(*videoRow, recordVideoColumn, record);
			for (const int column : {streamVideoColumn, recordVideoColumn}) {
				if (videoRow->checkState(column) != Qt::Checked)
					continue;
				for (int index = 0; index < videoRow->childCount(); ++index) {
					if (videoRow->child(index)->checkState(column) != Qt::Checked) {
						videoRow->setCheckState(column, Qt::PartiallyChecked);
						break;
					}
				}
			}
		}
		if (audioRow && !audioRow->childCount())
			delete audioRow;
	};
	for (const auto &root : roots)
		addBranch(addBranch, root, nullptr, nullptr, true, true, false);

	if (!globalAudio.empty()) {
		const auto path = QByteArrayLiteral("global");
		auto *group = addRow(*audio_, nullptr, {}, ui("Global OBS audio", "Общий звук OBS"), path, false);
		for (const auto &source : globalAudio)
			addAudio(Node{source, path + '/' + obs_source_get_uuid(source), {}}, group);
	}
	if (!unused.empty()) {
		const auto path = QByteArrayLiteral("unused");
		const auto label = ui("Sources outside scenes", "Источники вне сцен");
		auto *videoGroup = addRow(*video_, nullptr, {}, label, path, false);
		auto *audioGroup = addRow(*audio_, nullptr, {}, label, path, false);
		for (const auto &source : unused)
			addBranch(addBranch, Node{source, path + '/' + obs_source_get_uuid(source), {}},
				  videoGroup, audioGroup, true, true, false);
		if (!videoGroup->childCount())
			delete videoGroup;
		if (!audioGroup->childCount())
			delete audioGroup;
	}

	std::string streamScene;
	std::string recordScene;
	{
		std::shared_lock lock(mutex_);
		streamScene = streamScene_;
		recordScene = recordScene_;
	}
	for (auto [box, selected] : {std::pair{streamSceneBox_, &streamScene}, std::pair{recordSceneBox_, &recordScene}}) {
		const QSignalBlocker signal(box);
		box->clear();
		box->addItem(ui("Current OBS program", "Текущая сцена OBS"), QByteArray{});
		for (const auto &root : roots)
			box->addItem(QString::fromUtf8(obs_source_get_name(root.source)), root.path);
		box->setCurrentIndex(std::max(0, box->findData(QByteArray::fromStdString(*selected))));
	}
	restoreTree(*video_, videoState);
	restoreTree(*audio_, audioState);
}

void Routes::edit(QTreeWidgetItem *item, int column, bool audio)
{
	if (column == 0 || loading_ || exiting_ || !item->data(column, Qt::CheckStateRole).isValid())
		return;
	const bool checked = item->checkState(column) != Qt::Unchecked;
	if (!audio) {
		setVideoBranch(item, column, checked);
		saveChanges();
		return;
	}
	const QByteArray uuid = item->data(0, Qt::UserRole).toByteArray();
	Source source(obs_get_source_by_uuid(uuid.constData()), obs_source_release);
	if (!source || obs_source_removed(source.get()))
		return;

	Route route = get(source.get());
	if (column == streamAudioColumn) {
		route.streamAudio = checked;
		route.streamAudioConfigured = true;
	} else if (column == monitorColumn) {
		route.monitor = checked;
		route.monitorConfigured = true;
	} else {
		const uint32_t bit = 1u << (column - firstTrackColumn);
		if (checked)
			route.recordingTracks |= bit;
		else
			route.recordingTracks &= ~bit;
	}
	route.audioConfigured = route.streamAudioConfigured || route.monitorConfigured || route.recordingTracks != 0;
	{
		std::unique_lock lock(mutex_);
		routes_.insert_or_assign(uuid.constData(), route);
	}
	saveChanges();
}

void Routes::chooseScene(bool recording)
{
	if (loading_ || exiting_)
		return;
	auto *box = recording ? recordSceneBox_ : streamSceneBox_;
	const QByteArray uuid = box->currentData().toByteArray();
	{
		std::unique_lock lock(mutex_);
		(recording ? recordScene_ : streamScene_) = uuid.toStdString();
	}
	if (!uuid.isEmpty()) {
		for (int index = 0; index < video_->topLevelItemCount(); ++index) {
			auto *row = video_->topLevelItem(index);
			if (row->data(0, Qt::UserRole).toByteArray() == uuid) {
				setVideoBranch(row, recording ? recordVideoColumn : streamVideoColumn, true);
				break;
			}
		}
	}
	saveChanges();
}

void Routes::setVideoBranch(QTreeWidgetItem *item, int column, bool checked)
{
	const auto set = [&](QTreeWidgetItem *row, bool whole) {
		const QByteArray uuid = row->data(0, Qt::UserRole).toByteArray();
		if (uuid.isEmpty())
			return;
		Source source(obs_get_source_by_uuid(uuid.constData()), obs_source_release);
		if (!source || obs_source_removed(source.get()))
			return;
		Route route = get(source.get());
		if (column == streamVideoColumn) {
			route.streamVideo = checked;
		} else {
			route.recordVideo = checked;
			route.recordExcluded = !checked;
			if (whole && isContainer(source.get()))
				route.recordWhole = checked;
		}
		std::unique_lock lock(mutex_);
		routes_.insert_or_assign(uuid.constData(), route);
	};
	const auto updateChildren = [&](const auto &self, QTreeWidgetItem *row) -> void {
		set(row, true);
		for (int index = 0; index < row->childCount(); ++index)
			self(self, row->child(index));
	};
	updateChildren(updateChildren, item);
	if (checked) {
		for (auto *parent = item->parent(); parent; parent = parent->parent())
			set(parent, false);
	}
}

void Routes::saveChanges()
{
	if (onChanged_)
		onChanged_();
	obs_frontend_save();
	queueRefresh();
}

void Routes::watchScenes(const std::vector<OBSSource> &scenes)
{
	std::set<obs_source_t *> current;
	for (const auto &scene : scenes)
		current.insert(scene.Get());
	std::erase_if(watchedScenes_, [&](const OBSWeakSource &weak) {
		OBSSourceAutoRelease source = obs_weak_source_get_source(weak);
		if (!source)
			return true;
		if (current.erase(source.Get()))
			return false;
		auto *handler = obs_source_get_signal_handler(source);
		for (const char *signal : sceneSignals)
			signal_handler_disconnect(handler, signal, sourceChanged, this);
		return true;
	});
	for (auto *source : current) {
		auto *handler = obs_source_get_signal_handler(source);
		for (const char *signal : sceneSignals)
			signal_handler_connect(handler, signal, sourceChanged, this);
		OBSWeakSourceAutoRelease weak = obs_source_get_weak_source(source);
		watchedScenes_.emplace_back(weak.Get());
	}
}

} // namespace sceneroute
