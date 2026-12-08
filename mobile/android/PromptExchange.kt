package dev.opentunnel.vpn.core

import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.util.concurrent.ArrayBlockingQueue

/** One published question and its reply, with identity checked under the same lock. */
internal class PromptExchange<P : Any, R : Any>(
    private val id: (P) -> Long,
    private val cancellation: R,
    private val accepts: (P, R) -> Boolean = { _, _ -> true },
) {
    private class Waiting<P, R>(val prompt: P) {
        val replies = ArrayBlockingQueue<R>(1)
        var answered = false
    }

    private var waiting: Waiting<P, R>? = null
    private val state = MutableStateFlow<P?>(null)
    val pending = state.asStateFlow()

    fun await(prompt: P, cancelled: () -> Boolean, timeoutMs: Long = 180_000): R {
        val entry = Waiting<P, R>(prompt)
        synchronized(this) {
            if (cancelled()) return cancellation
            waiting?.replies?.offer(cancellation)
            waiting = entry
            state.value = prompt
        }
        return try {
            PromptWait.await(entry.replies, cancelled, timeoutMs) ?: cancellation
        } finally {
            synchronized(this) {
                // A retiring worker must not clear a newer worker's question.
                if (waiting === entry) {
                    waiting = null
                    state.value = null
                }
            }
        }
    }

    fun submit(promptId: Long, result: R): Boolean = synchronized(this) {
        val entry = waiting ?: return false
        if (id(entry.prompt) != promptId || entry.answered || !accepts(entry.prompt, result)) return false
        entry.answered = entry.replies.offer(result)
        entry.answered
    }
}
