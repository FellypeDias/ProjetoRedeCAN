package com.example.projetocluster

internal data class VehicleTelemetry(
    val seta: String,
    val farol: String,
    val portaAberta: Boolean,
    val rotacaoRpm: Int,
    val velocidadeKmh: Int,
    val cruiseAtivo: Boolean,
    val velocidadeCruiseKmh: Int,
    val temperaturaMotorC: Int,
    val odometroKm: Double,
    val combustivelPct: Int,
    val iluminacaoPct: Int,
    val freioAcionado: Boolean
) {
    companion object {
        private val telemetryPattern = Regex(
            """^\{\s*"seta"\s*:\s*"(desligado|esquerda|direita|alerta)"\s*,\s*"farol"\s*:\s*"(desligado|baixo|medio|alto|erro)"\s*,\s*"porta"\s*:\s*"(aberta|fechada)"\s*,\s*"rotacao"\s*:\s*(\d+)\s*,\s*"velocidade"\s*:\s*(\d+)\s*,\s*"cruise_control"\s*:\s*(true|false)\s*,\s*"velocidade_cruise"\s*:\s*(\d+)\s*,\s*"temperatura_motor"\s*:\s*(\d+)\s*,\s*"odometro"\s*:\s*(\d+(\.\d+)?)\s*,\s*"combustivel"\s*:\s*(\d+)\s*,\s*"iluminacao"\s*:\s*(\d+)\s*,\s*"freio"\s*:\s*(true|false)\s*\}\s*$"""
        )

        fun isTripResetCommand(line: String): Boolean =
            line.trim() == """{"command":"reset_trip"}"""

        fun parseMuteStateCommand(line: String): Boolean? =
            when (line.trim()) {
                """{"command":"mute","muted":true}""" -> true
                """{"command":"mute","muted":false}""" -> false
                else -> null
            }

        fun parse(line: String): VehicleTelemetry? {
            val fields = telemetryPattern.matchEntire(line.trim())?.groupValues ?: return null
            val odometroKm = fields[9].toDoubleOrNull() ?: return null

            val telemetry = VehicleTelemetry(
                seta = fields[1],
                farol = fields[2],
                portaAberta = fields[3] == "aberta",
                rotacaoRpm = fields[4].toIntOrNull() ?: return null,
                velocidadeKmh = fields[5].toIntOrNull() ?: return null,
                cruiseAtivo = fields[6] == "true",
                velocidadeCruiseKmh = fields[7].toIntOrNull() ?: return null,
                temperaturaMotorC = fields[8].toIntOrNull() ?: return null,
                odometroKm = odometroKm,
                combustivelPct = fields[11].toIntOrNull() ?: return null,
                iluminacaoPct = fields[12].toIntOrNull() ?: return null,
                freioAcionado = fields[13] == "true"
            )

            return telemetry.takeIf {
                it.rotacaoRpm in 0..10_000 &&
                    it.velocidadeKmh in 0..255 &&
                    it.velocidadeCruiseKmh in 0..255 &&
                    it.temperaturaMotorC in 0..150 &&
                    it.odometroKm.isFinite() && it.odometroKm >= 0.0 &&
                    it.combustivelPct in 0..100 &&
                    it.iluminacaoPct in 0..100
            }
        }
    }
}
