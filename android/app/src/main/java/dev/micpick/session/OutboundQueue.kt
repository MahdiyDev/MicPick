package dev.micpick.session

import java.util.concurrent.TimeUnit
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/**
 * Outgoing frame queue feeding the single socket-writer thread.
 * Control frames have priority and are never dropped. Audio is bounded: when full the OLDEST
 * audio frame is dropped, so latency stays bounded under Bluetooth backpressure (PROTOCOL.md §7).
 */
class OutboundQueue(audioCapacity: Int) {
    private val lock = ReentrantLock()
    private val notEmpty = lock.newCondition()
    private val drained = lock.newCondition()
    private val control = ArrayDeque<ByteArray>()
    private val audio = ArrayDeque<ByteArray>()
    private var closed = false

    @Volatile var audioCapacity: Int = audioCapacity.coerceAtLeast(1)
        set(v) { field = v.coerceAtLeast(1) }

    var droppedAudio = 0L
        private set

    fun offerControl(frame: ByteArray): Boolean = lock.withLock {
        if (closed) return false
        control.addLast(frame)
        notEmpty.signal()
        true
    }

    /** Returns the number of old audio frames dropped to make room (0 normally). */
    fun offerAudio(frame: ByteArray): Int = lock.withLock {
        if (closed) return 0
        var dropped = 0
        while (audio.size >= audioCapacity) {
            audio.removeFirst()
            dropped++
        }
        droppedAudio += dropped
        audio.addLast(frame)
        notEmpty.signal()
        dropped
    }

    /** Next frame (control first), or null on timeout / when closed. */
    fun take(timeoutMs: Long): ByteArray? = lock.withLock {
        var nanos = TimeUnit.MILLISECONDS.toNanos(timeoutMs)
        while (control.isEmpty() && audio.isEmpty()) {
            if (closed || nanos <= 0) return null
            nanos = notEmpty.awaitNanos(nanos)
        }
        val f = control.removeFirstOrNull() ?: audio.removeFirst()
        if (control.isEmpty() && audio.isEmpty()) drained.signalAll()
        f
    }

    /** Waits until everything queued so far has been taken by the writer. */
    fun awaitDrained(timeoutMs: Long): Boolean = lock.withLock {
        var nanos = TimeUnit.MILLISECONDS.toNanos(timeoutMs)
        while (control.isNotEmpty() || audio.isNotEmpty()) {
            if (closed || nanos <= 0) return false
            nanos = drained.awaitNanos(nanos)
        }
        true
    }

    val audioDepth: Int get() = lock.withLock { audio.size }

    fun clearAudio() = lock.withLock { audio.clear() }

    fun close() = lock.withLock {
        closed = true
        notEmpty.signalAll()
        drained.signalAll()
    }
}
