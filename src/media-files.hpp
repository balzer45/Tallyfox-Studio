/*
 * Tallyfox Studio - turn files and folders into inputs of the right kind
 * (dropped on the window, or the AddInput function with a path)
 */
#pragma once

#include <QString>
#include <QStringList>

struct obs_data;

namespace MediaFiles {

enum class Kind { Unknown, Video, Audio, Image, Web, Text, Project, Folder };

Kind kindOf(const QString &path);
QString kindName(Kind k);

/* file name filter for open dialogs: "*.mp4 *.mov ..." */
QString videoPatterns();
QString imagePatterns();
QString audioPatterns();

/* settings for a local video or music file: hardware decoding (VideoToolbox, NVDEC,
 * VA-API...; FFmpeg falls back to software when there is none) */
void applyMediaFileSettings(obs_data *s, const QString &path, bool video);

struct Result {
	QStringList keys;     /* inputs made, in order */
	QStringList skipped;  /* "name: why" */
	QStringList projects; /* .tallyfox files (opened by the caller) */
};

/* makes one input per file (a folder of pictures becomes a slideshow, a folder of
 * videos or music a playlist when VLC is installed, otherwise one input per file),
 * placed from position `insertAt` (-1 = at the end) */
Result addPaths(const QStringList &paths, int insertAt = -1);

} // namespace MediaFiles
