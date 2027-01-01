package app.shlorp

import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.channels.FileChannel
import java.nio.file.Files
import org.junit.Assert.*
import org.junit.Test

class BigTest {
    private fun line(path: String, size: Long) =
        path.toByteArray().let {
            ByteBuffer.allocate(18 + it.size).putShort(it.size.toShort()).put(it).putLong(size).putLong(0)
        }
            .array()

    private fun tree(vararg lines: Pair<String, Long>) =
        Tree.from(lines.map { (path, size) -> line(path, size) }.reduce(ByteArray::plus))

    private fun refused(what: String, act: () -> Unit) =
        assertThrows(what, BadMessage::class.java) { act() }

    @Test
    fun offer() {
        val there = Big.from(Big("Goa 2026.mov", 5L shl 30, 3, false).bytes)
        assertEquals("Goa 2026.mov", there.name)
        assertEquals(5L shl 30, there.size)
        assertEquals(3, there.count)
        assertFalse(there.isSent)
        val sent = Big.from(Big("Trip", 1, 1, true, isSent = true).bytes)
        assertTrue(sent.isSent && sent.isFolder)
        refused("nothing at all") { Big.from(Big("x", 1, 0).bytes) }
        refused("less than nothing") { Big.from(Big("x", -1).bytes) }
    }

    @Test
    fun strangeNames() {
        val odd = tree("../../x" to 1, "a/b" to 1, "A/B" to 1, "/c" to 1)
        // the same as in BigTests.swift and peer.cpp
        assertEquals(listOf("File/File/x", "a/b", "a/B 2", "c"), odd.entries.map { it.path })
        val hidden = tree(".env" to 1, ".ENV" to 1, "v1.5 a" to 1, "V1.5 a" to 1, "b.c" to 1, "B.c" to 1)
        assertEquals(
            listOf(".env", ".ENV 2", "v1.5 a", "V1.5 a 2", "b.c", "B 2.c"),
            hidden.entries.map { it.path },
        )
        refused("nothing") { Tree.from(ByteArray(0)) }
        refused("no name") { tree("/" to 0) }
        refused("a folder with a size") { tree("a/" to 1) }
        refused("less than nothing") { tree("a" to -1) }
        refused("more than there are numbers") { tree("a" to Long.MAX_VALUE) }
        refused("cut off") { Tree.from(line("a", 1).copyOf(12)) }
    }

    @Test
    fun thereAndBack() {
        val root = Files.createTempDirectory("big").toFile()
        try {
            val to = File(root, "to").apply { mkdirs() }
            val sizes = listOf(0, 3, 1_300_000, 5, Tree.PIECE)
            val held =
                sizes.mapIndexed { i, size ->
                    val f = File(root, "$i.bin").apply { writeBytes(randomBytes(size)) }
                    Held(f.name, size.toLong(), FileChannel.open(f.toPath()), f::lastModified)
                }
            File(to, "1.bin").writeText("in the way")
            val tree = Tree.of(held)
            assertEquals(tree, Tree.from(tree.wire))

            val seal = Seal(ByteArray(32) { it.toByte() }).Hand()
            val (plain, sealed, back) = List(3) { ByteArray(Tree.PIECE + 16) }
            val sink = Sink(Tree.from(tree.wire), to)
            fun carry(source: Source) =
                generateSequence(source::take).forEach { piece ->
                    val n = seal.close(piece, plain, source.read(piece, plain), sealed, 0)
                    assertEquals(tree.length(piece), seal.open(piece, sealed, n, back))
                    sink.write(piece, back)
                    source.left(piece)
                }
            // the line breaks after one piece, and the rest comes later
            sink.write(0, plain.also { Source(tree, held, 0).read(0, it) })
            assertEquals(1, sink.firstMissing)
            val rest = Source(tree, held, sink.firstMissing)
            carry(rest)
            assertEquals(tree.size, rest.sent)
            assertTrue(sink.isFull)
            val names = sink.finish().map { it.name }
            assertEquals(listOf("0.bin", "1 2.bin", "2.bin", "3.bin", "4.bin"), names)
            names.forEachIndexed { i, name ->
                val was = File(root, "$i.bin")
                assertArrayEquals(name, was.readBytes(), File(to, name).readBytes())
                assertEquals(was.lastModified(), File(to, name).lastModified())
            }

            File(root, "2.bin").setLastModified(1)
            assertThrows("changed meanwhile", IOException::class.java) {
                Source(tree, held, 0).read(1, plain)
            }
            Sink(tree, to).run {
                val hidden = to.listFiles()!!.single { it.name.startsWith(Sink.PREFIX) }
                hidden.setWritable(false)
                assertThrows("the disk refuses", DiskTrouble::class.java) { write(0, plain) }
                assertEquals("so it is still missing", 0, firstMissing)
                hidden.setWritable(true)
                write(0, plain)
                assertEquals(1, firstMissing)
                drop()
            }
            assertEquals("nothing is left of half a folder", 6, to.list()!!.size)
            held.forEach { it.close() }
        } finally {
            root.deleteRecursively()
        }
    }
}
