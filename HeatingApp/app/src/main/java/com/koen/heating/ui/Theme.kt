package com.koen.heating.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

private val Background = Color(0xFF101216)
private val Card = Color(0xFF1C2027)
private val Raised = Color(0xFF2B313B)
private val Warm = Color(0xFFFF8A3D)
private val Text = Color(0xFFF2EFEA)
private val MutedText = Color(0xFFA7ADB8)

private val Colors = darkColorScheme(
    primary = Warm,
    onPrimary = Background,
    primaryContainer = Warm,
    onPrimaryContainer = Background,
    secondaryContainer = Raised,
    onSecondaryContainer = Text,
    tertiaryContainer = Raised,
    onTertiaryContainer = Text,
    background = Background,
    onBackground = Text,
    surface = Background,
    onSurface = Text,
    surfaceVariant = Raised,
    onSurfaceVariant = MutedText,
    surfaceContainerLow = Card,
    surfaceContainer = Card,
    surfaceContainerHigh = Card,
    surfaceContainerHighest = Raised,
    outline = MutedText,
    error = Color(0xFFFF6B6B),
    errorContainer = Color(0xFF4A2024),
    onErrorContainer = Color(0xFFFFD9D9),
)

@Composable
fun HeatingTheme(content: @Composable () -> Unit) = MaterialTheme(colorScheme = Colors, content = content)
