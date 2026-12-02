package dev.micpick.transport

import java.io.Closeable
import java.io.InputStream
import java.io.OutputStream

/** A connected, reliable byte stream to the PC (an RFCOMM socket in production). */
interface Link : Closeable {
    val input: InputStream
    val output: OutputStream
    val peerName: String
}

/** Opens a [Link]. [connect] blocks; [cancel] aborts a connect in progress from another thread. */
interface Connector {
    val targetName: String
    fun connect(): Link
    fun cancel()
}
