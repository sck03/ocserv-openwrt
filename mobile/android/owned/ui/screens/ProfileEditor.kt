package dev.opentunnel.vpn.ui.screens

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import dev.opentunnel.vpn.data.ProfileEdit
import dev.opentunnel.vpn.data.ProfileField
import dev.opentunnel.vpn.data.VpnProfile
import dev.opentunnel.vpn.util.Net
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.launch

/** One edit session owns draft validation and persistence results; the screen owns rendering/navigation. */
class ProfileEditor(profile: VpnProfile) {
    enum class Failure { SAVE, DELETE, FORGET_CERTIFICATE }

    var draft by mutableStateOf(profile)
    var editedFields by mutableStateOf(emptySet<ProfileField>())
    var dnsText by mutableStateOf(profile.customDnsServers.joinToString("\n"))
        private set
    private var baseline by mutableStateOf(profile)
    var busy by mutableStateOf(false)
        private set
    var failure by mutableStateOf<Failure?>(null)
        private set
    var triedSaving by mutableStateOf(false)
        private set

    val nameError get() = draft.name.trim().isBlank()
    val serverError get() = draft.server.trim().isBlank()
    val mtuError get() = draft.mtu > 0 && draft.mtu !in 576..1500
    val dpdError get() = draft.overrideDpdTimeout && draft.dpdSeconds !in 1..86400
    val dnsError get() = draft.customDnsServers.size > 3 || draft.customDnsServers.any { !Net.isValidIp(it) }
    val valid get() = !nameError && !serverError && !mtuError && !dpdError && !dnsError
    val changed get() = draft != baseline

    fun editDns(text: String) {
        dnsText = text
        draft = draft.copy(customDnsServers = text.lines().map(String::trim).filter(String::isNotEmpty))
    }

    fun save(scope: CoroutineScope, persist: suspend (ProfileEdit) -> VpnProfile, completed: () -> Unit): Boolean {
        triedSaving = true
        if (busy || !valid) return false
        val submitted = draft
        val edit = ProfileEdit(submitted.copy(name = submitted.name.trim(), server = submitted.server.trim()), editedFields)
        return operate(scope, Failure.SAVE) {
            val saved = persist(edit)
            val unchanged = draft == submitted
            baseline = saved
            draft = if (unchanged) saved else draft.copy(id = saved.id,
                caCertPath = if (draft.caCertPath == submitted.caCertPath) saved.caCertPath else draft.caCertPath,
                userCertPath = if (draft.userCertPath == submitted.userCertPath) saved.userCertPath else draft.userCertPath,
                privateKeyPath = if (draft.privateKeyPath == submitted.privateKeyPath) saved.privateKeyPath else draft.privateKeyPath)
            if (unchanged) {
                editedFields = emptySet()
                dnsText = saved.customDnsServers.joinToString("\n")
                completed()
            }
        }
    }

    fun forgetCertificate(scope: CoroutineScope, forget: suspend (String, String) -> Unit) {
        val stored = baseline
        val pin = draft.trustedCertificate
        operate(scope, Failure.FORGET_CERTIFICATE) {
            forget(stored.id, stored.server)
            if (draft.trustedCertificate == pin) draft = draft.copy(trustedCertificate = "")
            baseline = baseline.copy(trustedCertificate = "")
        }
    }

    fun delete(scope: CoroutineScope, remove: suspend (String) -> Unit, completed: () -> Unit) {
        val id = draft.id
        operate(scope, Failure.DELETE) { remove(id); completed() }
    }

    private fun operate(scope: CoroutineScope, error: Failure, action: suspend () -> Unit): Boolean {
        if (busy) return false
        busy = true
        failure = null
        scope.launch {
            try { action() }
            catch (canceled: CancellationException) { throw canceled }
            catch (_: Exception) { failure = error }
            finally { busy = false }
        }
        return true
    }
}
