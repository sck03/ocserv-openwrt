import Foundation

// Value state for one editor. It has no tunnel, window, filesystem or Keychain ownership.
struct ProfileEditingState: Sendable {
    var profile = VPNProfile()
    var password = ""
    private(set) var fields: Set<ProfileEditField> = []

    mutating func select(_ value: VPNProfile, password: String = "") {
        profile = value
        self.password = password
        fields = []
    }
    mutating func editUsername(_ value: String) { profile.username = value; fields.insert(.username) }
    mutating func editPassword(_ value: String) { password = value; fields.insert(.password) }
    mutating func editPin(_ value: String) { profile.pin = value; fields.insert(.pin) }
    mutating func prepare(previous: VPNProfile?) {
        let prepared = ProfileEditPolicy.prepare(profile, previous: previous, password: password, edited: fields)
        profile = prepared.profile
        password = prepared.password
    }
}

struct ProfileSave: Sendable {
    let profiles: [VPNProfile]
    let profile: VPNProfile
    let password: String
}
