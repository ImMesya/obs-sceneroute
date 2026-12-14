#pragma once

#include <obs-frontend-api.h>
#include <obs.hpp>

#include <QObject>
#include <QPointer>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <shared_mutex>
#include <string>
#include <vector>

class QComboBox;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace sceneroute {

struct Route {
	bool streamVideo = true;
	bool recordVideo = false;
	bool recordWhole = false;
	bool recordExcluded = false;
	bool streamAudio = true;
	uint32_t recordingTracks = 0;
	bool monitor = false;
	bool audioConfigured = false;
	bool streamAudioConfigured = false;
	bool monitorConfigured = false;

	bool recordsVideo(bool inherited = false) const
	{
		return recordVideo || (inherited && !recordExcluded);
	}
};

class Routes final : public QObject {
public:
	explicit Routes(std::function<void()> onChanged);
	~Routes() override;

	bool attach();
	Route get(obs_source_t *source) const;
	OBSSourceAutoRelease selectedScene(bool recording) const;

private:
	static void saveCallback(obs_data_t *settings, bool saving, void *data);
	static void frontendEvent(obs_frontend_event event, void *data);
	static void sourceChanged(void *data, calldata_t *);

	void queueRefresh();
	void refresh();
	void edit(QTreeWidgetItem *item, int column, bool audio);
	void chooseScene(bool recording);
	void setVideoBranch(QTreeWidgetItem *item, int column, bool checked);
	void saveChanges();
	void watchScenes(const std::vector<OBSSource> &scenes);
	void disconnectSignals();

	std::function<void()> onChanged_;
	mutable std::shared_mutex mutex_;
	std::map<std::string, Route, std::less<>> routes_;
	std::string streamScene_;
	std::string recordScene_;
	std::vector<OBSWeakSource> watchedScenes_;
	QPointer<QTabWidget> dock_;
	QTreeWidget *video_ = nullptr;
	QTreeWidget *audio_ = nullptr;
	QComboBox *streamSceneBox_ = nullptr;
	QComboBox *recordSceneBox_ = nullptr;
	signal_handler_t *signals_ = nullptr;
	std::atomic_bool refreshQueued_ = false;
	bool registered_ = false;
	bool loading_ = false;
	bool exiting_ = false;
};

} // namespace sceneroute
