import Foundation

enum ProfileEditField: Sendable { case username, password, pin }

// Edit intent belongs to the current edit session, never to persisted secrets.
// Paths do not change the credential origin; host and effective port do.
enum CredentialOriginPolicy {
    static func origin(_ server: String) -> String {
        guard let url = VPNServerURL(server) else { return "" }
        return (url.host?.lowercased() ?? "") + ":" + String(url.port ?? 443)
    }
    static func inheritedFields(from previous: String, to candidate: String,
                                edited: Set<ProfileEditField>) -> Set<ProfileEditField> {
        guard origin(previous) != origin(candidate) else { return [] }
        return Set<ProfileEditField>([.username, .password, .pin]).subtracting(edited)
    }
}
