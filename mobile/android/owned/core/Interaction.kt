package dev.opentunnel.vpn.core

import androidx.compose.runtime.Immutable
import java.util.concurrent.atomic.AtomicLong

enum class PromptFieldType { TEXT, PASSWORD, SELECT }

@Immutable
data class PromptChoice(val value: String, val label: String)

@Immutable
data class PromptField(
    val name: String,
    val label: String,
    val type: PromptFieldType,
    val prefill: String = "",
    val choices: List<PromptChoice> = emptyList(),
)

/**
 * Something the tunnel thread needs a human to answer before it can continue.
 */
@Immutable
sealed interface UserPrompt {
    val id: Long

    /** An auth form the profile could not satisfy on its own (OTP, group, …). */
    @Immutable
    data class Auth(
        override val id: Long,
        val title: String,
        val banner: String? = null,
        val message: String? = null,
        val error: String? = null,
        val fields: List<PromptField>,
    ) : UserPrompt

    /** The server certificate is not trusted, and not the one we pinned. */
    @Immutable
    data class CertTrust(
        override val id: Long,
        val host: String,
        val reason: String,
        val fingerprint: String,
        val details: String,
    ) : UserPrompt
}

sealed interface PromptResult {
    data class Values(val values: Map<String, String>) : PromptResult
    data object Accept : PromptResult
    data object Cancel : PromptResult
}

/**
 * Bridges the (blocking, native) tunnel thread and the (async, Compose) UI.
 *
 * The tunnel thread calls [await], which parks until the UI calls [submit] or
 * the timeout expires. Only one prompt can be outstanding at a time, which
 * matches how libopenconnect drives authentication.
 */
object Interaction {

    private val ids = AtomicLong(0)
    private val exchange = PromptExchange<UserPrompt, PromptResult>(UserPrompt::id, PromptResult.Cancel) { prompt, result ->
        result == PromptResult.Cancel || when (prompt) {
            is UserPrompt.Auth -> result is PromptResult.Values
            is UserPrompt.CertTrust -> result == PromptResult.Accept
        }
    }
    val pending = exchange.pending

    /** Called from the tunnel thread. Cancellation and timeout both reject the question. */
    fun await(prompt: UserPrompt, cancelled: () -> Boolean = { false }): PromptResult =
        exchange.await(prompt, cancelled)

    /** Called from the UI thread. */
    fun submit(promptId: Long, result: PromptResult) = exchange.submit(promptId, result)

    fun nextId(): Long = ids.incrementAndGet()
}
