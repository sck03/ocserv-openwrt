plugins { alias(libs.plugins.kotlin.jvm) }
kotlin { jvmToolchain(17) }
sourceSets {
    main {
        kotlin.setSrcDirs(listOf(".."))
        kotlin.include("TrafficWindow.kt", "StatisticsPolicy.kt", "SessionControl.kt", "SessionOwner.kt", "SpeedHistory.kt", "AuthenticationPolicy.kt", "PromptWait.kt", "PromptExchange.kt")
    }
    test {
        kotlin.setSrcDirs(listOf(".."))
        kotlin.include("TrafficWindowTest.kt", "StatisticsPolicyTest.kt", "SessionControlTest.kt", "SessionOwnerTest.kt", "SpeedHistoryTest.kt", "AuthenticationPolicyTest.kt", "PromptWaitTest.kt", "PromptExchangeTest.kt")
    }
}
dependencies {
    implementation(libs.kotlinx.coroutines.core)
    testImplementation(libs.junit)
}
tasks.test { useJUnit() }
