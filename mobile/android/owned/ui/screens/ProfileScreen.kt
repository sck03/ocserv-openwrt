package dev.opentunnel.vpn.ui.screens

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.BackHandler
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.ui.graphics.Color
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.ArrowBack
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material.icons.rounded.Clear
import androidx.compose.material.icons.rounded.Delete
import androidx.compose.material.icons.rounded.ExpandLess
import androidx.compose.material.icons.rounded.ExpandMore
import androidx.compose.material.icons.rounded.Visibility
import androidx.compose.material.icons.rounded.VisibilityOff
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import dev.opentunnel.vpn.data.AppLanguage
import dev.opentunnel.vpn.data.VpnProfile
import dev.opentunnel.vpn.data.ProfileEdit
import dev.opentunnel.vpn.data.ProfileField
import dev.opentunnel.vpn.ui.components.SectionCard
import dev.opentunnel.vpn.util.HapticHelper
import dev.opentunnel.vpn.util.RememberScrollHaptic
import dev.opentunnel.vpn.util.Strings

private val REPORTED_OS = listOf(
    "android" to "Android",
    "linux-64" to "Linux 64-bit",
    "linux" to "Linux 32-bit",
    "win" to "Windows",
    "mac-intel" to "macOS",
    "apple-ios" to "iOS",
)

private val PROTOCOLS = listOf(
    "anyconnect" to "Cisco AnyConnect",
    "nc" to "Juniper Network Connect",
    "pulse" to "Ivanti / Pulse Connect Secure",
    "gp" to "Palo Alto GlobalProtect",
    "f5" to "F5 BIG-IP",
    "fortinet" to "Fortinet FortiGate",
    "array" to "Array Networks",
)

private val SOFTWARE_TOKENS by lazy {
    listOf("0" to "Disabled") + if (dev.opentunnel.vpn.core.NativeLibrary.isAvailable &&
        org.infradead.libopenconnect.LibOpenConnect.hasOATHSupport())
        listOf("2" to "TOTP", "3" to "HOTP") else emptyList()
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun ProfileScreen(
    profile: VpnProfile,
    appLanguage: AppLanguage = AppLanguage.SYSTEM,
    hapticFeedbackEnabled: Boolean = true,
    onSave: suspend (ProfileEdit) -> VpnProfile,
    onDelete: (suspend (String) -> Unit)? = null,
    onForgetCertificate: suspend (String, String) -> Unit,
    onBack: () -> Unit,
) {
    val lang = appLanguage
    val context = LocalContext.current
    val editor = remember(profile.id) { ProfileEditor(profile) }
    val scope = rememberCoroutineScope()
    var showPassword by remember { mutableStateOf(false) }
    var showAdvanced by remember { mutableStateOf(false) }
    var showDeleteConfirm by remember { mutableStateOf(false) }
    var showDiscardConfirm by remember { mutableStateOf(false) }

    val scrollState = rememberScrollState()
    RememberScrollHaptic(scrollState, hapticFeedbackEnabled)

    val handleSaveAndExit: () -> Unit = {
        if (editor.save(scope, onSave, onBack)) HapticHelper.performClick(context, hapticFeedbackEnabled)
    }

    val handleBackNavigation = {
        if (editor.busy) {
            Unit
        } else if (!editor.changed) {
            onBack()
        } else if (editor.valid) {
            handleSaveAndExit()
        } else {
            showDiscardConfirm = true
        }
    }

    BackHandler(onBack = handleBackNavigation)

    val caCertLauncher = rememberLauncherForActivityResult(ActivityResultContracts.GetContent()) { uri ->
        uri?.let { editor.editedFields += setOf(ProfileField.CA, ProfileField.PIN); editor.draft = editor.draft.copy(caCertPath = it.toString(), trustedCertificate = "") }
    }
    val userCertLauncher = rememberLauncherForActivityResult(ActivityResultContracts.GetContent()) { uri ->
        uri?.let { editor.editedFields += ProfileField.CERTIFICATE; editor.draft = editor.draft.copy(userCertPath = it.toString()) }
    }
    val privateKeyLauncher = rememberLauncherForActivityResult(ActivityResultContracts.GetContent()) { uri ->
        uri?.let { editor.editedFields += ProfileField.KEY; editor.draft = editor.draft.copy(privateKeyPath = it.toString()) }
    }

    Scaffold(
        containerColor = Color.Transparent,
        topBar = {
            TopAppBar(
                title = { Text(Strings.editProfileTitle(lang, editor.draft.name)) },
                navigationIcon = {
                    IconButton(onClick = handleBackNavigation, enabled = !editor.busy) {
                        Icon(Icons.Rounded.ArrowBack, contentDescription = "Back")
                    }
                },
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = Color.Transparent,
                ),
                actions = {
                    if (editor.draft.id.isNotBlank() && onDelete != null) {
                        IconButton(onClick = { showDeleteConfirm = true }, enabled = !editor.busy) {
                            Icon(
                                Icons.Rounded.Delete,
                                contentDescription = Strings.delete(lang),
                                tint = MaterialTheme.colorScheme.error,
                            )
                        }
                    }
                    TextButton(
                        onClick = handleSaveAndExit,
                        enabled = !editor.busy && (editor.valid || !editor.triedSaving),
                    ) {
                        Icon(Icons.Rounded.Check, contentDescription = null, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.size(6.dp))
                        Text(Strings.save(lang), fontWeight = FontWeight.Bold)
                    }
                },
            )
        },
    ) { padding ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(padding)
                .verticalScroll(scrollState)
                .padding(horizontal = 18.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp),
        ) {
            editor.failure?.let { failure ->
                val message = when (failure) {
                    ProfileEditor.Failure.SAVE -> Strings.profileSaveFailed(lang)
                    ProfileEditor.Failure.DELETE -> Strings.deleteProfileFailed(lang)
                    ProfileEditor.Failure.FORGET_CERTIFICATE -> Strings.forgetCertificateFailed(lang)
                }
                Text(message, color = MaterialTheme.colorScheme.error)
            }
            // ── Section 1: Essential Connection Information ──────────────────
            SectionCard(title = Strings.essentialConnection(lang)) {
                Column(
                    Modifier.padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    OutlinedTextField(
                        value = editor.draft.name,
                        enabled = !editor.busy,
                        onValueChange = { editor.draft = editor.draft.copy(name = it) },
                        label = { Text(Strings.profileName(lang)) },
                        placeholder = { Text(Strings.profileNameExample(lang)) },
                        singleLine = true,
                        isError = editor.triedSaving && editor.nameError,
                        supportingText = if (editor.triedSaving && editor.nameError) {
                            { Text(Strings.fieldRequired(lang), color = MaterialTheme.colorScheme.error) }
                        } else null,
                        shape = MaterialTheme.shapes.small,
                        modifier = Modifier.fillMaxWidth(),
                    )

                    OutlinedTextField(
                        value = editor.draft.server,
                        enabled = !editor.busy,
                        onValueChange = { editor.draft = editor.draft.copy(server = it) },
                        label = { Text(Strings.serverAddress(lang)) },
                        placeholder = { Text("vpn.example.com") },
                        singleLine = true,
                        isError = editor.triedSaving && editor.serverError,
                        supportingText = { Text(if (editor.triedSaving && editor.serverError) Strings.fieldRequired(lang) else Strings.serverCredentials(lang)) },
                        keyboardOptions = KeyboardOptions(
                            keyboardType = KeyboardType.Uri,
                            imeAction = ImeAction.Next,
                        ),
                        shape = MaterialTheme.shapes.small,
                        modifier = Modifier.fillMaxWidth(),
                    )

                    ProfileDropdown(
                        label = Strings.vpnProtocol(lang),
                        enabled = !editor.busy,
                        options = PROTOCOLS,
                        selected = editor.draft.protocol,
                        onSelected = { editor.draft = editor.draft.copy(protocol = it) },
                    )
                }
            }

            // ── Section 2: Credentials & Authentication ─────────────────────
            SectionCard(title = Strings.credentialsSecurity(lang)) {
                Column(
                    Modifier.padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    OutlinedTextField(
                        value = editor.draft.username,
                        enabled = !editor.busy,
                        onValueChange = { editor.editedFields += ProfileField.USERNAME; editor.draft = editor.draft.copy(username = it) },
                        label = { Text(Strings.username(lang)) },
                        singleLine = true,
                        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Next),
                        shape = MaterialTheme.shapes.small,
                        modifier = Modifier.fillMaxWidth(),
                    )

                    OutlinedTextField(
                        value = editor.draft.authGroup,
                        enabled = !editor.busy,
                        onValueChange = { editor.editedFields += ProfileField.GROUP; editor.draft = editor.draft.copy(authGroup = it) },
                        label = { Text(Strings.authGroup(lang)) },
                        singleLine = true,
                        shape = MaterialTheme.shapes.small,
                        modifier = Modifier.fillMaxWidth(),
                    )

                    OutlinedTextField(
                        value = editor.draft.password,
                        enabled = !editor.busy,
                        onValueChange = { editor.editedFields += ProfileField.PASSWORD; editor.draft = editor.draft.copy(password = it) },
                        label = { Text(Strings.password(lang)) },
                        supportingText = { Text(Strings.savedPasswordHint(lang)) },
                        singleLine = true,
                        visualTransformation = if (showPassword) VisualTransformation.None else PasswordVisualTransformation(),
                        keyboardOptions = KeyboardOptions(
                            keyboardType = KeyboardType.Password,
                            imeAction = ImeAction.Done,
                        ),
                        trailingIcon = {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                if (editor.draft.password.isNotEmpty()) {
                                    IconButton(onClick = { editor.draft = editor.draft.copy(password = "") }, enabled = !editor.busy) {
                                        Icon(
                                            imageVector = Icons.Rounded.Clear,
                                            contentDescription = Strings.clearPassword(lang),
                                        )
                                    }
                                }
                                IconButton(onClick = { showPassword = !showPassword }) {
                                    Icon(
                                        imageVector = if (showPassword) Icons.Rounded.VisibilityOff else Icons.Rounded.Visibility,
                                        contentDescription = if (showPassword) Strings.hidePassword(lang) else Strings.showPassword(lang),
                                    )
                                }
                            }
                        },
                        shape = MaterialTheme.shapes.small,
                        modifier = Modifier.fillMaxWidth(),
                    )

                    ProfileDropdown(
                        label = Strings.softwareToken(lang),
                        enabled = !editor.busy,
                        options = SOFTWARE_TOKENS,
                        selected = editor.draft.softwareTokenMode.toString(),
                        onSelected = { editor.draft = editor.draft.copy(softwareTokenMode = it.toIntOrNull() ?: 0) },
                    )

                    if (editor.draft.softwareTokenMode > 0) {
                        OutlinedTextField(
                            value = editor.draft.tokenString,
                            enabled = !editor.busy,
                            onValueChange = { editor.editedFields += ProfileField.TOKEN; editor.draft = editor.draft.copy(tokenString = it) },
                            label = { Text(Strings.tokenString(lang)) },
                            supportingText = { Text(Strings.savedTokenHint(lang)) },
                            singleLine = true,
                            shape = MaterialTheme.shapes.small,
                            modifier = Modifier.fillMaxWidth(),
                        )
                    }

                    ProfileCertificateField(lang, Strings.caCertificate(lang), editor.draft.caCertPath.isNotEmpty(), !editor.busy,
                        onSelect = { caCertLauncher.launch("*/*") }, onClear = { editor.editedFields += ProfileField.CA; editor.draft = editor.draft.copy(caCertPath = "") })
                    ProfileCertificateField(lang, Strings.userCertificate(lang), editor.draft.userCertPath.isNotEmpty(), !editor.busy,
                        onSelect = { userCertLauncher.launch("*/*") }, onClear = { editor.editedFields += ProfileField.CERTIFICATE; editor.draft = editor.draft.copy(userCertPath = "") })
                    ProfileCertificateField(lang, Strings.privateKey(lang), editor.draft.privateKeyPath.isNotEmpty(), !editor.busy,
                        onSelect = { privateKeyLauncher.launch("*/*") }, onClear = { editor.editedFields += ProfileField.KEY; editor.draft = editor.draft.copy(privateKeyPath = "") })

                    ProfileCheckboxLine(
                        title = Strings.savePassword(lang),
                        enabled = !editor.busy,
                        subtitle = Strings.savePasswordHint(lang),
                        checked = editor.draft.savePassword,
                        hapticEnabled = hapticFeedbackEnabled,
                        onCheckedChange = { editor.draft = editor.draft.copy(savePassword = it) },
                    )
                }
            }

            // ── Section 3: Advanced Network & Transport (Collapsible) ────────
            TextButton(
                onClick = { showAdvanced = !showAdvanced },
                modifier = Modifier.fillMaxWidth(),
            ) {
                Icon(
                    imageVector = if (showAdvanced) Icons.Rounded.ExpandLess else Icons.Rounded.ExpandMore,
                    contentDescription = null,
                )
                Spacer(Modifier.size(8.dp))
                Text(
                    if (showAdvanced) Strings.hideAdvancedOptions(lang) else Strings.advancedOptions(lang),
                    style = MaterialTheme.typography.labelLarge,
                    fontWeight = FontWeight.SemiBold,
                )
            }

            AnimatedVisibility(visible = showAdvanced) {
                Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
                    SectionCard(title = Strings.transportNetwork(lang)) {
                        Column(Modifier.padding(vertical = 4.dp)) {
                            ProfileToggleLine(
                                title = Strings.useDtls(lang),
                                enabled = !editor.busy,
                                subtitle = Strings.useDtlsHint(lang),
                                checked = editor.draft.enableDtls,
                                onCheckedChange = { editor.draft = editor.draft.copy(enableDtls = it) },
                            )
                            ProfileToggleLine(
                                title = Strings.enableIpv6(lang),
                                enabled = !editor.busy,
                                subtitle = Strings.enableIpv6Hint(lang),
                                checked = editor.draft.enableIpv6,
                                onCheckedChange = { editor.draft = editor.draft.copy(enableIpv6 = it) },
                            )
                            ProfileToggleLine(
                                title = Strings.allowLegacyCiphers(lang),
                                enabled = !editor.busy,
                                subtitle = Strings.legacyCiphersHint(lang),
                                checked = editor.draft.allowInsecureCrypto,
                                onCheckedChange = { editor.draft = editor.draft.copy(allowInsecureCrypto = it) },
                            )

                            Column(
                                Modifier.padding(horizontal = 16.dp, vertical = 12.dp),
                                verticalArrangement = Arrangement.spacedBy(14.dp),
                            ) {
                                OutlinedTextField(
                                    value = editor.dnsText,
                                    enabled = !editor.busy,
                                    onValueChange = editor::editDns,
                                    isError = editor.triedSaving && editor.dnsError,
                                    label = { Text(Strings.customDns(lang)) },
                                    supportingText = { Text(Strings.customDnsHint(lang)) },
                                    modifier = Modifier.fillMaxWidth(),
                                )
                                ProfileNumberField(
                                    label = "MTU override (576 - 1500)",
                                    enabled = !editor.busy,
                                    value = editor.draft.mtu,
                                    placeholder = "Automatic",
                                    isError = editor.mtuError,
                                    supportingText = if (editor.mtuError) Strings.invalidMtuRange(lang) else null,
                                    onValueChange = { editor.draft = editor.draft.copy(mtu = it) },
                                )
                            }
                        }
                    }

                    SectionCard(title = Strings.protocolTuning(lang)) {
                        Column(
                            Modifier.padding(16.dp),
                            verticalArrangement = Arrangement.spacedBy(14.dp),
                        ) {
                            ProfileDropdown(
                                label = Strings.reportedOs(lang),
                                enabled = !editor.busy,
                                options = REPORTED_OS,
                                selected = editor.draft.reportedOs,
                                onSelected = { editor.draft = editor.draft.copy(reportedOs = it) },
                            )

                            ProfileCheckboxLine(
                                title = Strings.disableXmlPost(lang),
                                enabled = !editor.busy,
                                subtitle = Strings.disableXmlPostSub(lang),
                                checked = editor.draft.disableXmlPost,
                                hapticEnabled = hapticFeedbackEnabled,
                                onCheckedChange = { editor.draft = editor.draft.copy(disableXmlPost = it) },
                            )

                            ProfileCheckboxLine(
                                title = Strings.requirePfs(lang),
                                enabled = !editor.busy,
                                subtitle = Strings.requirePfsSub(lang),
                                checked = editor.draft.requirePfs,
                                hapticEnabled = hapticFeedbackEnabled,
                                onCheckedChange = { editor.draft = editor.draft.copy(requirePfs = it) },
                            )

                            ProfileCheckboxLine(
                                title = Strings.overrideDpdTimeout(lang),
                                enabled = !editor.busy,
                                subtitle = Strings.overrideDpdTimeoutSub(lang),
                                checked = editor.draft.overrideDpdTimeout,
                                hapticEnabled = hapticFeedbackEnabled,
                                onCheckedChange = { editor.draft = editor.draft.copy(overrideDpdTimeout = it) },
                            )

                            if (editor.draft.overrideDpdTimeout) {
                                ProfileNumberField(
                                    label = Strings.dpdSeconds(lang),
                                    enabled = !editor.busy,
                                    value = editor.draft.dpdSeconds,
                                    placeholder = "30",
                                    isError = editor.dpdError,
                                    supportingText = if (editor.dpdError) "Use 1 to 86400 seconds" else null,
                                    onValueChange = { editor.draft = editor.draft.copy(dpdSeconds = it) },
                                )
                            }

                            OutlinedTextField(
                                value = editor.draft.userAgent,
                                enabled = !editor.busy,
                                onValueChange = { editor.draft = editor.draft.copy(userAgent = it) },
                                label = { Text(Strings.userAgentOverride(lang)) },
                                singleLine = true,
                                shape = MaterialTheme.shapes.small,
                                modifier = Modifier.fillMaxWidth(),
                            )
                        }
                    }

                    SectionCard(title = Strings.serverPin(lang)) {
                        OutlinedTextField(
                            value = editor.draft.trustedCertificate,
                            enabled = !editor.busy,
                            singleLine = true,
                            onValueChange = { pin ->
                                editor.editedFields += setOf(ProfileField.PIN, ProfileField.CA)
                                editor.draft = editor.draft.copy(trustedCertificate = pin.trim(), caCertPath = if (pin.isBlank()) editor.draft.caCertPath else "")
                            },
                            label = { Text("pin-sha256:…") },
                            supportingText = { Text(Strings.serverPinHint(lang)) },
                            modifier = Modifier.padding(16.dp).fillMaxWidth(),
                        )
                    }
                    if (editor.draft.trustedCertificate.isNotBlank()) {
                        SectionCard(title = Strings.pinnedCertificate(lang)) {
                            Column(Modifier.padding(16.dp)) {
                                Text(
                                    text = editor.draft.trustedCertificate,
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                                Spacer(Modifier.height(10.dp))
                                Button(
                                    onClick = {
                                        editor.forgetCertificate(scope, onForgetCertificate)
                                    },
                                    enabled = !editor.busy,
                                    shape = MaterialTheme.shapes.small,
                                ) {
                                    Text(Strings.forgetCertificate(lang))
                                }
                            }
                        }
                    }
                }
            }

            Spacer(Modifier.height(32.dp))
        }
    }

    if (showDeleteConfirm && onDelete != null) {
        AlertDialog(
            onDismissRequest = { showDeleteConfirm = false },
            title = { Text(Strings.delete(lang)) },
            text = { Text(Strings.deleteProfileConfirm(lang, editor.draft.displayName)) },
            confirmButton = {
                TextButton(onClick = {
                    showDeleteConfirm = false
                    editor.delete(scope, onDelete, onBack)
                }) {
                    Text(Strings.delete(lang), color = MaterialTheme.colorScheme.error, fontWeight = FontWeight.Bold)
                }
            },
            dismissButton = {
                TextButton(onClick = { showDeleteConfirm = false }) {
                    Text(Strings.cancel(lang))
                }
            },
        )
    }

    if (showDiscardConfirm) {
        AlertDialog(
            onDismissRequest = { showDiscardConfirm = false },
            title = { Text(Strings.unsavedChanges(lang)) },
            text = {
                Text(
                    Strings.discardInvalidProfile(lang)
                )
            },
            confirmButton = {
                TextButton(onClick = {
                    showDiscardConfirm = false
                    onBack()
                }) {
                    Text(
                        Strings.discardChanges(lang),
                        color = MaterialTheme.colorScheme.error,
                        fontWeight = FontWeight.Bold,
                    )
                }
            },
            dismissButton = {
                TextButton(onClick = { showDiscardConfirm = false }) {
                    Text(Strings.keepEditing(lang))
                }
            },
        )
    }
}
