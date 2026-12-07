package dev.opentunnel.vpn.core

import org.junit.Assert.*
import org.junit.Test

class AuthenticationPolicyTest {
    private fun decision(p: AuthenticationPolicy, id: String? = null, interactive: Int = 0,
                         pending: Int = 0, protocol: Boolean = false, notice: Boolean = false, error: Boolean = false) =
        p.decide(id, interactive, pending, protocol, notice, error)
    @Test fun savedPasswordIsOneShotAndNeverUsedForOtp() {
        val p = AuthenticationPolicy("secret")
        assertNull(p.takePassword(true))
        assertEquals("secret", p.takePassword(false))
        assertNull(p.takePassword(false))
        p.clear()
        assertNull(p.takePassword(false))
        for (name in listOf("otp", "secondary_password", "passcode", "verification"))
            assertTrue(AuthenticationPolicy.isToken(name, null))
        assertFalse(AuthenticationPolicy.isToken("password", "Password"))
    }
    @Test fun noticeAndErrorWithoutFieldsRequireConfirmation() {
        val p = AuthenticationPolicy("")
        assertEquals(AuthenticationPolicy.Decision.PROMPT, decision(p, notice = true))
        assertEquals(AuthenticationPolicy.Decision.PROMPT, decision(p, error = true))
        assertEquals(AuthenticationPolicy.Decision.PROMPT, decision(p, id = "success", error = true))
    }
    @Test fun successAndHiddenProtocolStepsContinue() {
        val p = AuthenticationPolicy("")
        assertEquals(AuthenticationPolicy.Decision.CONTINUE, decision(p, id = "success", notice = true))
        repeat(8) { assertEquals(AuthenticationPolicy.Decision.CONTINUE, decision(p, protocol = true)) }
        assertEquals(AuthenticationPolicy.Decision.CONTINUE, decision(p, interactive = 2))
        assertEquals(AuthenticationPolicy.Decision.PROMPT, decision(p, interactive = 2, pending = 1))
    }
    @Test fun repeatedSilentEmptyFormsAreRejected() {
        val p = AuthenticationPolicy("")
        assertEquals(AuthenticationPolicy.Decision.CONTINUE, decision(p))
        assertEquals(AuthenticationPolicy.Decision.REJECT, decision(p))
    }
    @Test fun untrustedAndOversizeExchangesCannotReleaseCredentials() {
        assertFalse(AuthenticationPolicy("secret").admit(2, false))
        assertFalse(AuthenticationPolicy("secret").admit(257, true))
        val p = AuthenticationPolicy("")
        repeat(64) { assertTrue(p.admit(2, true)) }
        assertFalse(p.admit(2, true))
    }
}
