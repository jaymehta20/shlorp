package app.shlorp

import java.io.File
import kotlinx.coroutines.Dispatchers.IO
import kotlinx.coroutines.withContext

/**
 * The history on the disk, so that it is still there after a restart: a small file for every copy,
 * next to the folder with the pictures and files themselves. Android encrypts this storage and
 * keeps other apps out of it, so nothing here is sealed again.
 */
class Shelf(private val folder: File, private val copies: File) {
    /** What is on the disk, and when it was copied. */
    private val kept = mutableMapOf<String, Long>()
    private val oneByOne = IO.limitedParallelism(1)

    /** Newest first. What cannot be read any more is deleted. */
    fun read(): List<Clip> =
        folder.listFiles().orEmpty()
            .mapNotNull { file ->
                runCatching { Clip.load(file.name, file.readBytes(), copies) }
                    .onSuccess { kept[it.id] = it.at }
                    .onFailure { file.delete() }
                    .getOrNull()
            }
            .sortedByDescending { it.at }

    /** Makes the disk the same as this list. */
    suspend fun keep(clips: List<Clip>) {
        val now = clips.filter { !it.brief && it.huge == null }.map { it to it.at }
        withContext(oneByOne) {
            folder.mkdirs()
            val ids = now.mapTo(mutableSetOf()) { it.first.id }
            (kept.keys - ids).forEach { File(folder, it).delete() }
            kept.keys.retainAll(ids)
            for ((clip, at) in now) if (kept[clip.id] != at)
                runCatching { // a full disk: next time
                    val new = File(folder, "new")
                    new.writeBytes(clip.saved(at))
                    if (new.renameTo(File(folder, clip.id))) kept[clip.id] = at
                }
        }
    }
}
