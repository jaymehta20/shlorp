// What the tests say to the trial build, and what it answers: see android/test/phone.ts. The real app
// has none of this.
package app.shlorp

import android.content.Intent
import android.net.Uri
import android.util.Log
import androidx.lifecycle.lifecycleScope
import java.io.File
import java.net.InetSocketAddress
import java.net.Socket
import kotlinx.coroutines.launch

internal fun Main.obey(i: Intent) {
    if (!BuildConfig.TRIAL) return
    val say = i.getStringExtra("do") ?: return
    val word = say.substringBefore(' ')
    val rest = say.substringAfter(' ', "")
    val m = model
    if (!m.loaded) return m.whenLoaded { obey(i) }
    /** Copied, and sent with the button. */
    fun sent(clip: Clip) {
        m.copied(clip)
        m.shown?.let { m.send(it.clip) }
    }
    when (word) {
        "pair" ->
            rest.split(' ').let { (id, host, port) ->
                m.link.pair(Found(id, "Trial Mac", MAC, host, port.toInt(), ""))
            }
        "add" -> m.link.startPairing()
        // a phone behind an emulator cannot be reached where the others think it is
        "at" ->
            rest.split(' ').let { (id, host, port) ->
                m.link.devices
                    .filter { it.id == id }
                    .forEach {
                        it.host = host
                        it.port = port.toInt()
                    }
                m.link.nudge()
            }
        // an emulator has no Bluetooth: the same, over the network
        "air" ->
            rest.split(' ').let { (id, host, port) ->
                val s = Socket()
                lifecycleScope.launch {
                    m.link.overAir(m.link.devices.first { it.id == id }, s) {
                        s.connect(InetSocketAddress(host, port.toInt()))
                        s.getInputStream() to s.getOutputStream()
                    }
                }
            }
        "codes" -> m.codes.set(rest == "on")
        "confirm" -> m.link.confirm()
        "look" -> m.copied(Clip.of(rest))
        "copy" -> sent(Clip.of(rest))
        "board" -> Model.trialBoard = rest
        // a picture or any other file, or several: a|b
        "load" -> m.load(rest.split('|').map { Uri.fromFile(File(it)) }, then = ::sent)
        "get" -> m.clips.first { it.huge != null }.let(m.link.carry::get)
        "stop" -> m.clips.first { it.moving != null }.let(m.link.carry::stop)
        "light" -> Model.trialLight = rest == "on"
        "update" -> rest.split(' ').let { (url, key) -> m.updater.check(url, key, true) }
        "install" -> m.updater.install()
        "mute" -> m.link.devices.filter { it.name == rest }.forEach { m.link.mute(it, !it.muted) }
        "clear" -> m.clear()
        "skip" -> m.guide.lesson = null
        "hurry" -> m.forgetAfter = rest.toLong()
        "forget" -> m.link.devices.filter { it.name == rest }.forEach(m.link::forget)
    }
    Log.i(
        "shlorp-trial",
        listOf(
                word,
                m.link.pairing,
                if (m.link.unanswered != null) "unanswered" else "",
                "id ${m.link.me} port ${m.link.port}",
                "devices " +
                    m.link.devices.map {
                        it.name +
                            (if (it.muted) " muted" else "") +
                            if (it.air) " air" else if (it.near) "" else " away"
                    },
                "shown ${m.shown?.clip?.title}",
                "gone ${m.gone?.title} sent ${m.gone?.sent?.size} left ${m.gone?.left?.size}",
                "clips ${m.clips.map { it.title }}",
                "huge " +
                    m.clips
                        .filter { it.huge != null }
                        .map { c ->
                            "${c.moving?.done} of ${c.huge!!.size} ${c.moving?.perSecond} " +
                                "waits ${c.moving?.waits} there ${c.there} ${c.trouble}"
                        },
                "waiting ${m.clips.count { it.left.isNotEmpty() }}",
                "files ${File(filesDir, "copies").list()?.size}",
                "kept ${File(filesDir, "history").list()?.size}",
                "board ${Model.trialBoard}",
                "version ${BuildConfig.VERSION_NAME} update ${m.updater.ready}",
                "lesson ${m.guide.lesson} hint ${m.guide.hint}",
                "found ${m.link.found.map { it.name }}",
            )
            .joinToString(" | "),
    )
}
