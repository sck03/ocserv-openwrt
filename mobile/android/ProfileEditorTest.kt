package dev.opentunnel.vpn

import dev.opentunnel.vpn.data.ProfileEdit
import dev.opentunnel.vpn.data.ProfileField
import dev.opentunnel.vpn.data.VpnProfile
import dev.opentunnel.vpn.ui.screens.ProfileEditor
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.test.runCurrent
import kotlinx.coroutines.test.runTest
import org.junit.Assert.*
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class ProfileEditorTest {
    private fun initial() = VpnProfile(id = "fixture", name = " Fixture ", server = " https://vpn.example.test ")

    @Test fun invalidDraftDoesNotInvokePersistence() = runTest {
        val editor = ProfileEditor(initial().copy(server = ""))
        var calls = 0
        assertFalse(editor.save(this, { calls++; it.profile }, {}))
        assertTrue(editor.triedSaving)
        assertTrue(editor.serverError)
        assertEquals(0, calls)
        assertFalse(editor.busy)
    }

    @Test fun failureRetainsDraftAndAllowsExplicitRetry() = runTest {
        val editor = ProfileEditor(initial())
        editor.draft = editor.draft.copy(name = "changed")
        assertTrue(editor.save(this, { throw IllegalStateException("disk") }, { fail("failed save navigated") }))
        runCurrent()
        assertFalse(editor.busy)
        assertEquals(ProfileEditor.Failure.SAVE, editor.failure)
        assertEquals("changed", editor.draft.name)
        assertTrue(editor.changed)
        var exited = false
        assertTrue(editor.save(this, { it.profile }, { exited = true }))
        runCurrent()
        assertTrue(exited)
        assertNull(editor.failure)
        assertFalse(editor.changed)
    }

    @Test fun delayedSaveRetainsNewEditsAndRejectsConcurrentOperations() = runTest {
        val editor = ProfileEditor(initial().copy(caCertPath = "content://original"))
        editor.editedFields = setOf(ProfileField.CA)
        val result = CompletableDeferred<VpnProfile>()
        var submitted: ProfileEdit? = null
        var exited = false
        assertTrue(editor.save(this, { submitted = it; result.await() }, { exited = true }))
        assertFalse(editor.save(this, { fail("duplicate save"); it.profile }, {}))
        editor.delete(this, { fail("delete overlapped save") }, {})
        runCurrent()
        assertEquals("Fixture", submitted!!.profile.name)
        editor.draft = editor.draft.copy(name = "new edit", userCertPath = "content://new")
        result.complete(submitted!!.profile.copy(caCertPath = "/private/imported-ca"))
        runCurrent()
        assertFalse(exited)
        assertFalse(editor.busy)
        assertEquals("new edit", editor.draft.name)
        assertEquals("content://new", editor.draft.userCertPath)
        assertEquals("/private/imported-ca", editor.draft.caCertPath)
        assertTrue(editor.changed)
    }

    @Test fun failedForgetPreservesCertificateAndNewPinSurvivesDelayedCompletion() = runTest {
        val editor = ProfileEditor(initial().copy(trustedCertificate = "old-pin"))
        editor.forgetCertificate(this) { _, _ -> throw IllegalStateException("disk") }
        runCurrent()
        assertEquals("old-pin", editor.draft.trustedCertificate)
        assertFalse(editor.changed)
        val finished = CompletableDeferred<Unit>()
        editor.forgetCertificate(this) { id, _ -> assertEquals("fixture", id); finished.await() }
        runCurrent()
        editor.draft = editor.draft.copy(trustedCertificate = "new-pin")
        finished.complete(Unit)
        runCurrent()
        assertEquals("new-pin", editor.draft.trustedCertificate)
        assertTrue(editor.changed)
        assertFalse(editor.busy)
    }
}
