package dev.opentunnel.vpn.core

import dev.opentunnel.vpn.data.VpnProfile
import org.infradead.libopenconnect.LibOpenConnect

/** Owns one authentication exchange. The runner owns transport and certificate trust. */
internal class TunnelAuthentication(
    private val profile: VpnProfile,
    password: String,
    private val cancelled: () -> Boolean,
    private val onCancel: () -> Unit,
) {
    private val policy = AuthenticationPolicy(password)
    private var groupApplied = false
    fun clear() = policy.clear()
    private fun cancel(): Int {
        onCancel()
        clear()
        return LibOpenConnect.OC_FORM_RESULT_CANCELLED
    }
    fun process(form: LibOpenConnect.AuthForm?, trusted: Boolean): Int {
        if (cancelled()) return cancel()
        form ?: return LibOpenConnect.OC_FORM_RESULT_ERR
        val options = form.opts.orEmpty()
        if (!policy.admit(options.size, trusted)) return cancel()
        options.forEach { VpnBus.remember(it.value) }
        form.banner?.trim()?.takeIf { it.isNotEmpty() }?.let { VpnBus.info(it) }
        form.error?.trim()?.takeIf { it.isNotEmpty() }?.let { VpnBus.error(it) }
        val group = form.authgroupOpt
        if (group != null && profile.authGroup.isNotBlank() && !groupApplied) {
            matchChoice(group.choices, profile.authGroup)?.let {
                groupApplied = true
                if (group.value != it.name) {
                    group.value = it.name
                    return LibOpenConnect.OC_FORM_RESULT_NEWGROUP
                }
            }
        }
        val active = options.filter { it.flags and LibOpenConnect.OC_FORM_OPT_IGNORE.toLong() == 0L }
        val pending = mutableListOf<LibOpenConnect.FormOpt>()
        var interactive = 0
        for (opt in active) {
            when (opt.type) {
                LibOpenConnect.OC_FORM_OPT_TEXT -> {
                    interactive++
                    if (profile.username.isNotBlank() && AuthenticationPolicy.isUsername(opt.name, opt.label))
                        opt.value = profile.username
                    else pending += opt
                }
                LibOpenConnect.OC_FORM_OPT_PASSWORD -> {
                    interactive++
                    val value = policy.takePassword(AuthenticationPolicy.isToken(opt.name, opt.label))
                    if (value != null) opt.value = value else pending += opt
                }
                LibOpenConnect.OC_FORM_OPT_SELECT -> {
                    interactive++
                    val choices = opt.choices.orEmpty()
                    val selected = profile.authGroup.takeIf { it.isNotBlank() }?.let { matchChoice(choices, it) }
                        ?: choices.singleOrNull()
                    if (selected != null) opt.value = selected.name else pending += opt
                }
                LibOpenConnect.OC_FORM_OPT_HIDDEN, LibOpenConnect.OC_FORM_OPT_TOKEN -> Unit
                else -> return cancel() // No implicit browser/SSO handler in this product.
            }
        }
        val decision = policy.decide(form.authID, interactive, pending.size, active.isNotEmpty(),
            !form.banner.isNullOrBlank() || !form.message.isNullOrBlank(), !form.error.isNullOrBlank())
        if (decision == AuthenticationPolicy.Decision.REJECT) return cancel()
        if (decision == AuthenticationPolicy.Decision.CONTINUE) return LibOpenConnect.OC_FORM_RESULT_OK
        if (cancelled() || pending.any { it.name.isNullOrBlank() } || pending.map { it.name }.distinct().size != pending.size)
            return cancel()
        val prompt = UserPrompt.Auth(
            id = Interaction.nextId(),
            title = form.authID?.trim()?.takeIf { it.isNotEmpty() } ?: "Sign in",
            banner = form.banner?.trim()?.takeIf { it.isNotEmpty() },
            message = form.message?.trim()?.takeIf { it.isNotEmpty() },
            error = form.error?.trim()?.takeIf { it.isNotEmpty() },
            fields = pending.map { toPromptField(it) },
        )
        val result = Interaction.await(prompt, cancelled)
        if (cancelled() || result !is PromptResult.Values || pending.any { it.name !in result.values }) return cancel()
        for (opt in pending) {
            val value = result.values.getValue(opt.name)
            if (opt.type == LibOpenConnect.OC_FORM_OPT_SELECT && opt.choices.orEmpty().none { it.name == value }) return cancel()
            VpnBus.remember(value)
            opt.value = value
        }
        return LibOpenConnect.OC_FORM_RESULT_OK
    }
    private fun matchChoice(choices: List<LibOpenConnect.FormChoice>?, wanted: String) = choices.orEmpty().firstOrNull {
        it.name.equals(wanted, ignoreCase = true) || it.label.equals(wanted, ignoreCase = true)
    }
    private fun toPromptField(opt: LibOpenConnect.FormOpt) = PromptField(
        name = opt.name.orEmpty(),
        label = opt.label?.trim()?.removeSuffix(":")?.takeIf { it.isNotEmpty() } ?: opt.name.orEmpty(),
        type = when (opt.type) {
            LibOpenConnect.OC_FORM_OPT_PASSWORD -> PromptFieldType.PASSWORD
            LibOpenConnect.OC_FORM_OPT_SELECT -> PromptFieldType.SELECT
            else -> PromptFieldType.TEXT
        },
        prefill = if (opt.type == LibOpenConnect.OC_FORM_OPT_TEXT && AuthenticationPolicy.isUsername(opt.name, opt.label)) profile.username else "",
        choices = opt.choices.orEmpty().map { PromptChoice(it.name.orEmpty(), it.label ?: it.name.orEmpty()) },
    )
}
