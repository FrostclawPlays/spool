#pragma once

#include <QString>

namespace CoverArt {

// Finds a cover image for a local media file and returns the path of an image
// file that desktop shells can load, or an empty string when there is none.
//
// The picture embedded in the file comes first (ID3 and FLAC pictures, MP4
// "covr", Matroska cover attachments). It is written to Spool's cache folder,
// because a shell cannot read it from inside the media file. Without one, an
// image next to the file counts: one named like the file, or cover, folder,
// front, albumart, album, poster, or thumb, in jpg, jpeg, png, or webp.
//
// This reads the file, so call it from a worker thread.
QString find(const QString &mediaFile);

} // namespace CoverArt
