package dev.opentunnel.vpn.core

import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.Assert.*
import org.junit.Test
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit

class PromptExchangeTest {
    private fun published(exchange: PromptExchange<Long, String>, id: Long) = runBlocking {
        withTimeout(2000) { exchange.pending.first { it == id } }
    }
    private fun wait(exchange: PromptExchange<Long, String>, id: Long) =
        CompletableFuture.supplyAsync { exchange.await(id, { false }, 3000) }

    @Test fun lateAnswerCannotAcceptANewerQuestion() {
        val exchange = PromptExchange<Long, String>({ it }, "cancel")
        val old = wait(exchange, 1)
        published(exchange, 1)
        assertTrue(exchange.submit(1, "cancel"))
        assertEquals("cancel", old.get(2, TimeUnit.SECONDS))
        val current = wait(exchange, 2)
        published(exchange, 2)
        assertFalse(exchange.submit(1, "accept"))
        assertEquals(2L, exchange.pending.value)
        assertTrue(exchange.submit(2, "accept"))
        assertEquals("accept", current.get(2, TimeUnit.SECONDS))
        assertFalse(exchange.submit(2, "accept"))
        assertNull(exchange.pending.value)
    }

    @Test fun retiringWorkerCannotEraseReplacement() {
        val exchange = PromptExchange<Long, String>({ it }, "cancel")
        val old = wait(exchange, 1)
        published(exchange, 1)
        val current = wait(exchange, 2)
        published(exchange, 2)
        assertEquals("cancel", old.get(2, TimeUnit.SECONDS))
        assertEquals(2L, exchange.pending.value)
        assertTrue(exchange.submit(2, "answer"))
        assertEquals("answer", current.get(2, TimeUnit.SECONDS))
    }

    @Test fun rejectsWrongReplyKindWithoutConsumingQuestion() {
        val exchange = PromptExchange<Long, String>({ it }, "cancel") { _, answer -> answer != "values" }
        val current = wait(exchange, 1)
        published(exchange, 1)
        assertFalse(exchange.submit(1, "values"))
        assertTrue(exchange.submit(1, "accept"))
        assertEquals("accept", current.get(2, TimeUnit.SECONDS))
    }

    @Test fun cancelledAndTimedOutQuestionsLeaveNoPendingState() {
        val exchange = PromptExchange<Long, String>({ it }, "cancel")
        assertEquals("cancel", exchange.await(1, { true }))
        assertNull(exchange.pending.value)
        assertEquals("cancel", exchange.await(2, { false }, 1))
        assertNull(exchange.pending.value)
        assertFalse(exchange.submit(2, "accept"))
    }

    @Test fun workerInterruptionRejectsItsQuestion() {
        val exchange = PromptExchange<Long, String>({ it }, "cancel")
        val result = CompletableFuture<String>()
        val worker = Thread { result.complete(exchange.await(1, { false })) }
        worker.start()
        published(exchange, 1)
        worker.interrupt()
        assertEquals("cancel", result.get(2, TimeUnit.SECONDS))
        worker.join(2000)
        assertFalse(worker.isAlive)
        assertNull(exchange.pending.value)
    }
}
