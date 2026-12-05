package com.example.projetocluster

import androidx.test.platform.app.InstrumentationRegistry
import androidx.test.ext.junit.runners.AndroidJUnit4

import org.junit.Test
import org.junit.runner.RunWith

import org.junit.Assert.*

/**
 * Instrumented test, which will execute on an Android device.
 *
 * See [testing documentation](http://d.android.com/tools/testing).
 */
@RunWith(AndroidJUnit4::class)
class ExampleInstrumentedTest {
    @Test
    fun useAppContext() {
        // Context of the app under test.
        val appContext = InstrumentationRegistry.getInstrumentation().targetContext
        assertEquals("com.example.projetocluster", appContext.packageName)
    }

    @Test
    fun parsesTelemetryWithAndroidRuntimeRegex() {
        val telemetry = VehicleTelemetry.parse(
            """{"seta":"esquerda","farol":"alto","porta":"aberta","rotacao":2450,"velocidade":72,"cruise_control":true,"velocidade_cruise":80,"temperatura_motor":95,"odometro":12.345,"combustivel":37,"iluminacao":64,"freio":false}"""
        )

        assertNotNull(telemetry)
        assertEquals(12.345, telemetry!!.odometroKm, 0.001)
        assertEquals(37, telemetry.combustivelPct)
    }
}