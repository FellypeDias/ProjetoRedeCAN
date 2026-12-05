package com.example.projetocluster

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class VehicleTelemetryTest {
    @Test
    fun recognizesTripResetCommand() {
        assertEquals(true, VehicleTelemetry.isTripResetCommand("""{"command":"reset_trip"}"""))
        assertEquals(false, VehicleTelemetry.isTripResetCommand("""{"command":"other"}"""))
    }

    @Test
    fun parsesMuteStateCommands() {
        assertEquals(true, VehicleTelemetry.parseMuteStateCommand("""{"command":"mute","muted":true}"""))
        assertEquals(false, VehicleTelemetry.parseMuteStateCommand("""{"command":"mute","muted":false}"""))
        assertNull(VehicleTelemetry.parseMuteStateCommand("""{"command":"mute"}"""))
    }

    @Test
    fun parsesTelemetryAndKeepsPotentiometerFuelValue() {
        val telemetry = VehicleTelemetry.parse(
            """{"seta":"esquerda","farol":"alto","porta":"aberta","rotacao":2450,"velocidade":72,"cruise_control":true,"velocidade_cruise":80,"temperatura_motor":95,"odometro":12.345,"combustivel":37,"iluminacao":64,"freio":false}"""
        )

        assertNotNull(telemetry)
        assertEquals(37, telemetry?.combustivelPct)
        assertEquals("esquerda", telemetry?.seta)
        assertEquals(12.345, telemetry?.odometroKm ?: 0.0, 0.001)
    }

    @Test
    fun rejectsInvalidSignalValuesAndMissingFields() {
        assertNull(VehicleTelemetry.parse("""{"seta":"parado"}"""))
        assertNull(
            VehicleTelemetry.parse(
                """{"seta":"alerta","farol":"baixo","porta":"fechada","rotacao":1200,"velocidade":40,"cruise_control":false,"velocidade_cruise":0,"temperatura_motor":90,"odometro":1.0,"combustivel":101,"iluminacao":20,"freio":false}"""
            )
        )
    }
}
