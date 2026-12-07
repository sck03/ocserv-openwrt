package dev.opentunnel.vpn.core

/** Bounded authentication decisions, independent of JNI, Android and UI. */
internal class AuthenticationPolicy(password: String) {
    enum class Decision { CONTINUE, PROMPT, REJECT }
    private var password = password
    private var attempts = 0
    private var emptyForms = 0

    fun admit(options: Int, trusted: Boolean): Boolean = ++attempts <= 64 && options <= 256 && trusted
    fun clear() { password = "" }
    fun takePassword(token: Boolean): String? {
        if (token || password.isEmpty()) return null
        return password.also { clear() }
    }
    fun decide(authID: String?, interactive: Int, pending: Int, protocolFields: Boolean,
               notice: Boolean, error: Boolean): Decision {
        if (pending > 0) return Decision.PROMPT
        if (interactive > 0) return Decision.CONTINUE
        if (authID == "success" && !error) return Decision.CONTINUE
        if (notice || error) return Decision.PROMPT
        if (protocolFields) return Decision.CONTINUE
        return if (++emptyForms <= 1) Decision.CONTINUE else Decision.REJECT
    }
    companion object {
        fun isUsername(name: String?, label: String?): Boolean {
            val n = name.orEmpty().lowercase()
            val l = label.orEmpty().lowercase()
            return n.contains("user") || n.contains("uname") || n.contains("login") ||
                n == "id" || l.contains("user") || l.contains("login") || l.contains("email")
        }
        fun isToken(name: String?, label: String?): Boolean {
            val text = (name.orEmpty() + " " + label.orEmpty()).lowercase()
            return listOf("token", "otp", "one-time", "secondary", "verification", "passcode", "second password")
                .any { it in text }
        }
    }
}
