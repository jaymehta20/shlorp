// Keys and messages, described in PROTOCOL.md. The same as mac/Sources/Core/Crypto.swift, byte for
// byte.
package app.shlorp

import java.io.Closeable
import java.io.DataInputStream
import java.io.EOFException
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.math.BigInteger
import java.net.Socket
import java.nio.ByteBuffer
import java.security.AlgorithmParameters
import java.security.KeyFactory
import java.security.KeyPairGenerator
import java.security.MessageDigest
import java.security.PrivateKey
import java.security.PublicKey
import java.security.SecureRandom
import java.security.interfaces.ECPublicKey
import java.security.spec.ECGenParameterSpec
import java.security.spec.ECParameterSpec
import java.security.spec.ECPoint
import java.security.spec.ECPublicKeySpec
import java.security.spec.PKCS8EncodedKeySpec
import javax.crypto.Cipher
import javax.crypto.KeyAgreement
import javax.crypto.Mac
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

/** Others may only send tiny messages until they have proved who they are. */
const val MAX_HANDSHAKE = 512
const val MAX_ROSTER = 64 shl 10
/** Nobody removes that many devices. One that says so must not make the roster too big to send. */
const val MAX_REMOVED = 1000
const val MAX_CLIP = 64 shl 20
const val MAX_FRAME = MAX_CLIP + 1024

object Kind {
    const val HELLO: Byte = 1
    const val CLIP: Byte = 2
    const val ACK: Byte = 3
    const val CONFIRM: Byte = 4
    const val PING: Byte = 5
    const val PONG: Byte = 6
    const val ROSTER: Byte = 7
    const val GET: Byte = 8
    const val FILES: Byte = 9
    const val END: Byte = 10
}

class BadMessage : IOException()

fun randomBytes(n: Int) = ByteArray(n).also { SecureRandom().nextBytes(it) }

fun sha256(vararg parts: ByteArray): ByteArray =
    MessageDigest.getInstance("SHA-256").run {
        parts.forEach(::update)
        digest()
    }

fun ByteArray.hex() = joinToString("") { "%02x".format(it) }

fun String.unhex() = chunked(2).map { it.toInt(16).toByte() }.toByteArray()

private fun hmac(key: ByteArray, vararg parts: ByteArray) =
    Mac.getInstance("HmacSHA256").run {
        init(SecretKeySpec(key, "HmacSHA256"))
        parts.forEach(::update)
        doFinal()
    }

/** HKDF with SHA-256. One block is enough: nothing here needs more than 32 bytes. */
fun hkdf(secret: ByteArray, salt: ByteArray, info: String, count: Int = 32) =
    hmac(hmac(salt, secret), info.toByteArray(), byteArrayOf(1)).copyOf(count)

fun pairingCode(shared: ByteArray, transcript: ByteArray): String {
    val n = ByteBuffer.wrap(hkdf(shared, transcript, "shlorp2 code", 4)).int.toUInt() % 1_000_000u
    return n.toString().padStart(6, '0')
}

/** A P-256 key, for one connection or for good. */
class Key private constructor(private val private: PrivateKey, val public: ByteArray) {
    /** To keep it: the public half, then the private one. */
    fun save() = (public + private.encoded).hex()

    companion object {
        fun load(saved: String) =
            saved.unhex().let {
                Key(
                    KeyFactory.getInstance("EC")
                        .generatePrivate(PKCS8EncodedKeySpec(it.copyOfRange(65, it.size))),
                    it.copyOf(65),
                )
            }

        operator fun invoke() =
            KeyPairGenerator.getInstance("EC")
                .run {
                    initialize(ECGenParameterSpec("secp256r1"))
                    generateKeyPair()
                }
                .let { pair ->
                    Key(
                        pair.private,
                        (pair.public as ECPublicKey).w.let {
                            byteArrayOf(4) + it.affineX.bytes32() + it.affineY.bytes32()
                        },
                    )
                }

        private fun BigInteger.bytes32() =
            toByteArray().let { b ->
                ByteArray(32).also {
                    val n = minOf(32, b.size)
                    b.copyInto(it, 32 - n, b.size - n)
                }
            }
    }

    fun shared(peer: ByteArray): ByteArray =
        KeyAgreement.getInstance("ECDH").run {
            init(private)
            doPhase(publicKey(peer), true)
            generateSecret()
        }
}

fun publicKey(peer: ByteArray): PublicKey {
    if (peer.size != 65 || peer[0] != 4.toByte()) throw BadMessage()
    val curve =
        AlgorithmParameters.getInstance("EC").run {
            init(ECGenParameterSpec("secp256r1"))
            getParameterSpec(ECParameterSpec::class.java)
        }
    val x = BigInteger(1, peer.copyOfRange(1, 33))
    val y = BigInteger(1, peer.copyOfRange(33, 65))
    // a point that is not on the curve could leak our key
    val p = (curve.curve.field as java.security.spec.ECFieldFp).p
    if (
        x >= p ||
            y >= p ||
            (y * y - (x * x * x + curve.curve.a * x + curve.curve.b)).mod(p) != BigInteger.ZERO
    )
        throw BadMessage()
    return KeyFactory.getInstance("EC").generatePublic(ECPublicKeySpec(ECPoint(x, y), curve))
}

/** One encrypted conversation. TCP keeps the order, so the nonce is a counter. */
class Secure(
    shared: ByteArray,
    pairSecret: ByteArray,
    transcript: ByteArray,
    called: Boolean = false,
) {
    private val up =
        SecretKeySpec(hkdf(shared + pairSecret, transcript, "shlorp2 caller>called"), "AES")
    private val down =
        SecretKeySpec(hkdf(shared + pairSecret, transcript, "shlorp2 called>caller"), "AES")
    private val sendKey = if (called) down else up
    private val receiveKey = if (called) up else down
    private var sent = 0L
    private var received = 0L

    private fun cipher(mode: Int, key: SecretKeySpec, n: Long) =
        Cipher.getInstance("AES/GCM/NoPadding").apply {
            init(
                mode,
                key,
                GCMParameterSpec(128, ByteBuffer.allocate(12).putInt(0).putLong(n).array()),
            )
        }

    /** `plain` is the kind byte and then the body: one array, because a photo can be 64 MB. */
    fun seal(plain: ByteArray): ByteArray =
        cipher(Cipher.ENCRYPT_MODE, sendKey, sent++).doFinal(plain)

    fun seal(kind: Byte, body: ByteArray) = seal(byteArrayOf(kind) + body)

    fun open(data: ByteArray): ByteArray {
        if (data.size < 17) throw BadMessage()
        return cipher(Cipher.DECRYPT_MODE, receiveKey, received++).doFinal(data)
    }
}

val ByteArray.kind
    get() = this[0]
val ByteArray.body
    get() = copyOfRange(1, size)

/**
 * Length-prefixed messages over the network or, too slow for photos, over Bluetooth. Blocking: only
 * call it off the main thread.
 */
class Wire(
    line: Closeable,
    input: InputStream,
    internal val output: OutputStream,
    val slow: Boolean = false,
) : AutoCloseable by line {
    constructor(socket: Socket) : this(socket, socket.getInputStream(), socket.getOutputStream())

    private val socket = if (slow) null else line as Socket
    internal val input = DataInputStream(input.buffered(1 shl 16))
    var limit = MAX_HANDSHAKE
    /** When something came in, also when it was only a part of a message. */
    @Volatile
    var heard = System.nanoTime()
        private set

    /** The other side has said HELLO, so it has the keys it says it has. */
    @Volatile var greeted = false
    val closed
        get() = socket?.isClosed == true

    /** When the message that was read last started to come in. */
    var began = 0L
        private set

    /** How long a read may take. Bluetooth has no such thing. */
    var patience = 0
        set(ms) {
            field = ms
            socket?.soTimeout = ms
        }

    /** Where the other side is. */
    val host
        get() = socket?.inetAddress?.hostAddress?.substringBefore('%')

    fun read(): ByteArray {
        val n = input.readInt()
        began = System.currentTimeMillis()
        if (n <= 0 || n > limit) throw BadMessage()
        val all = ByteArray(n) // big ones only after the other side has proved who it is
        var at = 0
        while (at < n) {
            val got = input.read(all, at, n - at)
            if (got < 0) throw EOFException()
            at += got
            heard = System.nanoTime()
        }
        return all
    }

    fun write(body: ByteArray) {
        if (body.size < 1024)
            output.write(ByteBuffer.allocate(4 + body.size).putInt(body.size).put(body).array())
        else {
            output.write(ByteBuffer.allocate(4).putInt(body.size).array())
            output.write(body)
        }
        output.flush()
    }
}
