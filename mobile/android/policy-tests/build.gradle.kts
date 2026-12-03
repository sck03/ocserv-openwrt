plugins { kotlin("jvm") version "2.4.21" }
kotlin { jvmToolchain(17) }
sourceSets {
    main {
        kotlin.setSrcDirs(listOf(".."))
        kotlin.include("TrafficWindow.kt", "StatisticsPolicy.kt", "SessionControl.kt", "SessionOwner.kt", "SpeedHistory.kt")
    }
    test {
        kotlin.setSrcDirs(listOf(".."))
        kotlin.include("TrafficWindowTest.kt", "StatisticsPolicyTest.kt", "SessionControlTest.kt", "SessionOwnerTest.kt", "SpeedHistoryTest.kt")
    }
}
dependencies {
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-core:1.9.0")
    testImplementation("junit:junit:4.13.2")
}
tasks.test { useJUnit() }
