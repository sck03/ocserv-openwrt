package dev.opentunnel.vpn.core

import org.junit.Assert.*
import org.junit.Test

class TunnelStateTest {
    @Test fun dtlsNegotiationAndFallbackPreserveTunnelIdentity() {
        val initial = TunnelInfo(server = "vpn.test", ipv4 = "10.77.0.2",
            dns = listOf("10.77.0.1"), profileDisplayName = "Home")
        val tls = initial.withTransport("TLS", null, null, null)
        val dtls = tls.withTransport("TLS", "DTLS", null, "LZS")
        assertEquals("DTLS", dtls.dtlsCipher)
        assertEquals("Home", dtls.profileDisplayName)
        assertEquals(initial.dns, dtls.dns)
        assertEquals(initial.ipv4, dtls.ipv4)
        assertSame(dtls, dtls.withTransport("TLS", "DTLS", null, "LZS"))
        assertEquals(tls, dtls.withTransport("TLS", null, null, null))
    }
}
