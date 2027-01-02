package app.shlorp

import java.io.File
import java.nio.file.Files
import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Test

class WireTest {
    private fun b(n: Int, count: Int) = ByteArray(count) { n.toByte() }

    /** The same numbers come out of Crypto.swift: CoreTests.testSameNumbersAsAndroid. */
    @Test
    fun sameNumbersAsTheMac() {
        assertEquals(
            "6443f94780f62200f7c136208eeba59324fd60e7bd2e278b65aa6b43107a76c8",
            hkdf(b(1, 32), b(2, 32), "shlorp2 pair").hex(),
        )
        assertEquals("229202", pairingCode(b(1, 32), b(2, 32)))
        assertEquals(
            "0ad6441ee1d390a51f65b5dc0c4e5bfb0e508b9a292e",
            Secure(b(1, 32), b(3, 32), b(2, 32)).seal(Kind.HELLO, "Pixel".toByteArray()).hex(),
        )
    }

    @Test
    fun bothSidesAgree() {
        val a = Key()
        val c = Key()
        val s = a.shared(c.public)
        assertArrayEquals(s, c.shared(a.public))
        assertEquals(32, s.size)
        val phone = Secure(s, b(3, 32), b(2, 32))
        val computer = Secure(s, b(3, 32), b(2, 32), called = true)
        repeat(3) {
            val m = computer.open(phone.seal(Kind.CLIP, b(it, 100_000)))
            assertEquals(Kind.CLIP, m.kind)
            assertArrayEquals(b(it, 100_000), m.body)
        }
        assertThrows(Exception::class.java) {
            computer.open(phone.seal(1, b(0, 4)).also { it[0]++ })
        }
        assertThrows(BadMessage::class.java) { a.shared(c.public.also { it[40]++ }) }
    }

    /** The same list as CoreTests.testUpdates on the Mac. */
    @Test
    fun updates() {
        val folder = File(System.getProperty("user.dir")!!, "../../release")
        val list = File(folder, "test.txt").readBytes()
        val key = File(folder, "test.key").readText()
        assertEquals("0.2", Update.newer(list, "android", 1, key)?.version)
        assertNull(Update.newer(list, "android", 2, key))
        assertNull(Update.newer(list, "windows", 1, key))
        assertNull(Update.newer(list, "android", 1))
        assertNull(Update.newer(list.copyOf().also { it[it.size - 5]++ }, "android", 1, key))
        for (n in listOf(0, 1, 40, 128, 129, 140)) assertNull(
            Update.newer(list.copyOf(n), "android", 1, key),
        )
    }

    @Test
    fun looks() {
        fun look(s: String) = Clip.of(s).look
        assertEquals(Clip.Look.Color, look("#2F6FED"))
        assertEquals(Clip.Look.Link, look("github.com/x"))
        assertEquals(Clip.Look.Code, look("npm run build && x"))
        assertEquals(Clip.Look.Text, look("Order 40-2291"))
        assertEquals(Clip.Look.Text, look("e.g. this/that"))
        assertEquals("two lines", Clip.of("  two\n\tlines ").title)
        assertEquals("a.b/c", Clip.of("https://www.a.b/c").title)
        val c =
            Clip.fromMessage(
                Clip.of("hé 👋").message(at = System.currentTimeMillis() - 90_000),
                File("x"),
                "Mac",
            )
        assertEquals("hé 👋", c.text)
        assertEquals("Mac", c.from)
        assertEquals(90.0, (System.currentTimeMillis() - c.at) / 1000.0, .5)
    }

    /** The examples that every system shares. */
    @Test
    fun copies() {
        val lines =
            File("../../test/copies.txt").readText().replace("~", "").trimEnd('\n').split('\n')
        val examples = lines.filter { !it.startsWith("#") }.map { it.split('\t') }
        assertTrue(examples.size > 30)
        for ((kind, text, want) in examples.map { it + "" }) {
            val clip = Clip.of(text)
            when (kind) {
                "secret" -> assertEquals(Clip.Look.Secret to want, clip.look to clip.title)
                "plain" -> assertNotEquals(text, Clip.Look.Secret, clip.look)
                "clean" -> assertEquals(want, clean(text))
                "open" -> assertEquals(want, clip.opens ?: "")
                "call" -> assertEquals(want, clip.calls ?: "")
                else -> fail(kind)
            }
        }
    }

    @Test
    fun pictures() {
        val folder = Files.createTempDirectory("shlorp").toFile()
        try {
            val jpg = byteArrayOf(0xFF.toByte(), 0xD8.toByte()) + b(7, 300_000)
            val sent = Clip.save(jpg.inputStream(), folder)!!
            assertEquals("jpg", sent.file!!.extension)
            assertEquals(jpg.size, sent.size)
            val got = Clip.fromMessage(sent.message(), File(folder, "other"), "Mac")
            assertArrayEquals(jpg, got.file!!.readBytes())
            assertEquals(sent.id, got.id)
            assertTrue(got.same(sent))
            assertFalse(got.same(Clip.save(b(7, 9).inputStream(), folder)!!))
            assertNull(
                Clip.save(
                    object : java.io.InputStream() {
                        override fun read() = 1

                        override fun read(b: ByteArray) = b.size

                        override fun read(b: ByteArray, o: Int, n: Int) = n
                    },
                    folder,
                ),
            )
            assertEquals(
                3,
                folder.list()!!.size,
            ) // two pictures and the other folder: nothing half saved stays
        } finally {
            folder.deleteRecursively()
        }
    }

    @Test
    fun files() {
        val folder = Files.createTempDirectory("shlorp").toFile()
        try {
            val sent = Clip.save("%PDF".byteInputStream(), folder, "Tax 2026.pdf")!!
            assertEquals(Clip.Look.File, sent.look)
            val m = sent.message()
            assertEquals("\u0003\u000cTax 2026.pdf%PDF", m.decodeToString(21))
            val got = Clip.fromMessage(m, File(folder, "other"), "Mac")
            assertEquals("Tax 2026.pdf", got.title)
            assertEquals("%PDF", got.file!!.readText())
            assertEquals("pdf", got.file!!.extension)
            assertTrue(got.same(sent))
            for (bad in listOf("\u0000abc", "\u0004a.b", "\u0003a.b")) assertThrows(
                BadMessage::class.java,
            ) {
                Clip.fromMessage(m.copyOf(21) + 3 + bad.toByteArray(), folder, "Mac")
            }
        } finally {
            folder.deleteRecursively()
        }
    }

    /** The same rules as testSeveralFiles on the Mac. */
    @Test
    fun severalFiles() {
        val folder = Files.createTempDirectory("shlorp").toFile()
        fun pack(vararg all: Pair<String, String>) =
            Clip.save(all.map { (name, what) -> name to { what.byteInputStream() } }, folder)
        fun partsIn(c: Clip) =
            c.parts.map { p ->
                p.name to
                    java.io.ByteArrayOutputStream().also { c.copy(p, it) }.toByteArray().decodeToString()
            }
        try {
            val sent = pack("a.txt" to "one", "A.txt" to "", "../b" to "three")!!
            val m = sent.message()
            assertEquals(
                "\u0004\u0005a.txt\u0000\u0000\u0000\u0003one" +
                    "\u0005A.txt\u0000\u0000\u0000\u0000\u0004.._b\u0000\u0000\u0000\u0005three",
                m.decodeToString(21),
            )
            val other = File(folder, "other")
            val got = Clip.fromMessage(m, other, "Mac")
            assertEquals("3 files: a.txt, A 2.txt, .._b", got.title)
            assertEquals(Clip.Look.File, got.look)
            assertEquals(8, got.size)
            assertEquals(listOf("a.txt" to "one", "A 2.txt" to "", ".._b" to "three"), partsIn(got))
            assertTrue(got.same(sent))
            for (bad in
                listOf(
                    "",
                    "\u0001a\u0000\u0000\u0000\u0001x", // only one
                    "\u0001a\u0000\u0000\u0000\u0000\u0001b\u0000\u0000\u0000\u0000", // both empty
                    "\u0001a\u0000\u0000\u0000\u0001x\u0001b\u0000\u0000\u0000\u0009x", // cut off
                    "\u0001a\u0000\u0000\u0000\u0001x\u0000\u0000\u0000\u0000\u0001x", // no name
                )) assertThrows(bad, BadMessage::class.java) {
                Clip.fromMessage(m.copyOf(21) + 4 + bad.toByteArray(), File(folder, "bad"), "Mac")
            }
            assertThrows(Exception::class.java) {
                Clip.fromMessage(m.copyOf(m.size - 1), File(folder, "bad"), "Mac")
            }
            assertEquals(0, File(folder, "bad").list().orEmpty().size)
        } finally {
            folder.deleteRecursively()
        }
    }

    /** What waits for a device: small ones first, and of each size the newest. */
    @Test
    fun queueOrder() {
        fun parcel(bytes: Int, at: Long) = Parcel(Clip.of("x".repeat(bytes)), at = at)
        val old = parcel(1, 1)
        val new = parcel(256 shl 10, 2)
        val large = parcel((256 shl 10) + 1, 4)
        val older = parcel(300 shl 10, 3)
        val waiting = mutableListOf(older, old, large, new)
        val order = List(4) { waiting.next { true }!!.also(waiting::remove) }
        assertEquals(listOf(new, old, large, older), order)
        assertEquals(null, waiting.next { true })
    }

    /** Quit, and start again. */
    @Test
    fun history() = runBlocking {
        val folder = Files.createTempDirectory("shlorp").toFile()
        val copies = File(folder, "copies")
        val disk = File(folder, "history")
        try {
            val words = Clip.of("नमस्ते 👋").also { it.at = 3000 }
            val photo =
                Clip.save((byteArrayOf(0xFF.toByte(), 0xD8.toByte()) + b(7, 99)).inputStream(), copies)!!
            photo.at = 5000
            val file = Clip.save("%PDF".byteInputStream(), copies, "Tax.pdf", device = "Mac")!!
            file.at = 4000
            val many =
                Clip.save(listOf("a", "b").map { it to { it.byteInputStream() } }, copies)!!
            many.at = 1000
            val key = Clip.of("4242 4242 4242 4242")
            val code = Clip.of("123456").also { it.brief = true }
            val all = listOf(photo, file, words, many)
            Shelf(disk, copies).keep(all + key + code)
            assertEquals(4, disk.list()!!.size) // secrets and codes never get there
            val shelf = Shelf(disk, copies)
            val back = shelf.read()
            assertEquals(all.map { it.id to it.title }, back.map { it.id to it.title })
            assertEquals(listOf(5000L, 4000L, 3000L, 1000L), back.map { it.at })
            assertEquals(listOf(null, "Mac", null, null), back.map { it.from })
            for ((a, b) in all zip back) assertTrue(a.title, a.same(b))
            assertEquals(all.map { it.size }, back.map { it.size })

            words.at = 6000 // sent again
            shelf.keep(listOf(words, photo, file))
            file.file!!.delete()
            File(disk, photo.id).writeText("broken")
            assertEquals(listOf(words.id), Shelf(disk, copies).read().map { it.id })
            assertEquals(listOf(words.id), disk.list()!!.toList())
        } finally {
            folder.deleteRecursively()
        }
    }

    /** The same names as in CoreTests.swift and win/test/peer.cpp. */
    @Test
    fun fileNames() {
        for ((name, safe) in
            listOf(
                "Tax 2026.pdf" to "Tax 2026.pdf",
                ".env" to ".env",
                ".." to "File",
                "" to "File",
                "../a/b.txt" to ".._a_b.txt",
                "a:b?.pdf " to "a_b_.pdf",
                "a. . " to "a",
                "a\u202Egpj.exe" to "agpj.exe",
                "नमस्ते 👋.md" to "नमस्ते 👋.md",
                "x".repeat(300) + ".pdf" to "x".repeat(176) + ".pdf",
                "x".repeat(175) + ".exe and twenty letters" to "x".repeat(175) + ".exe",
            )) assertEquals(safe, name.asFileName())
    }

    /** The same as testNameInTheAir on the Mac. */
    @Test
    fun nameInTheAir() =
        assertEquals(
            "73686c6f72703261fa34196d34bd",
            airName(ByteArray(16) { it.toByte() }, 20817).hex(),
        )

    @Test
    fun loginCodes() {
        for ((message, code) in
            listOf(
                "123456 is your OTP for login. Do not share it." to "123456",
                "Your Google verification code is G-482913" to "482913",
                "Your WhatsApp code: 123-456" to "123456",
                "Use code 7781 to sign in" to "7781",
                "Rs 24500 debited from a/c XX4321. OTP is 908172 for card ending 7788" to "908172",
                "INR 15,000.00 at AMAZON, card ending 1234. 553201 is your one time password" to
                    "553201",
                "Dear customer, 602214 is the OTP for txn of Rs.1999 on 30-12-2026. Call 18001234567" to
                    "602214",
                "Your Steam code is K7XM2" to "K7XM2",
                "验证码 382910，5分钟内有效" to "382910",
                "Tu código es 4821." to "4821",
                "Your code is 1234.\n\n@example.com #998877" to "998877",
                "Your login code\n550 912\nexpires at 10:45" to "550912",
                "See you at 10:45 in room 12" to null,
                "Paid $5000 on 12/12/2026" to null,
            )) assertEquals(message, code, codeIn(message))
    }

    @Test
    fun whoIsOurs() {
        val a = Circle(port = 1234)
        val b = Circle()
        val c = Circle()
        fun Circle.asDevice(name: String) =
            Device(id.hex(), key.public, MAC, name, "192.168.1.9", 65000)
        a.devices += listOf(b.asDevice("Büro"), c.asDevice("Studio"))
        assertEquals(a.key.public.hex(), Key.load(a.key.save()).public.hex())
        assertEquals(1234, Hello(a.hello("Pixel")).port)
        // a name goes into notifications and logs
        for ((sent, shown) in
            listOf(
                "Pi\txel\r\n" to "Pixel",
                "a\u007Fb\u0085c\u2028d\u202Ee\u2066f" to "abcdef",
                "\u200E \n" to "Device",
                "x".repeat(50) to "x".repeat(40),
                // 120 bytes are sent, and a letter that is cut there goes
                "😀".repeat(50) to "😀".repeat(30),
                "ab" + "😀".repeat(30) to "ab" + "😀".repeat(29),
            )) assertEquals(shown, Hello(a.hello(sent)).name)
        b.merge(a.roster()).let {
            assertFalse(it.me)
            assertEquals(listOf("Studio"), it.new.map { d -> d.name })
            assertEquals(65000, it.new[0].port)
            assertEquals("192.168.1.9", it.new[0].host)
        }
        assertTrue(b.merge(a.roster()).new.isEmpty())
        a.removed += c.id.hex()
        a.devices.removeAt(1)
        assertEquals("Studio", b.merge(a.roster()).gone.single().name)
        assertTrue(b.devices.isEmpty())
        b.merge(Circle().apply { devices += c.asDevice("Studio") }.roster())
        assertTrue("removed wins for good", b.devices.isEmpty())
        assertTrue(c.merge(a.roster()).me)
        val fresh = Circle().apply { devices += a.asDevice("Pixel") }.roster()
        assertThrows(BadMessage::class.java) { b.merge(fresh + byteArrayOf(1, 2, 3)) }
        assertTrue("nothing of a damaged one counts", b.devices.isEmpty())
        b.merge(fresh)
        var many = byteArrayOf()
        repeat(3000) { many += byteArrayOf(0) + randomBytes(16) }
        assertEquals("Pixel", b.merge(many + 0 + a.id).gone.single().name)
        assertTrue("the roster stays small", b.roster().size < MAX_ROSTER / 2)
        assertThrows(BadMessage::class.java) { b.merge(many + many) }
    }
}
