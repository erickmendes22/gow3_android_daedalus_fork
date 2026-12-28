package com.gow3.android.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CutCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.gow3.android.ui.components.LauncherColors

@Composable
internal fun NordicChoice(label: String, selected: Boolean, modifier: Modifier, onClick: () -> Unit) {
    val c = LauncherColors
    val shape = CutCornerShape(7.dp)
    Box(modifier.heightIn(min = 48.dp).clip(shape)
        .background(if (selected) c.crimson else c.navSurface)
        .border(1.dp, c.gold.copy(alpha = if (selected) 0.95f else 0.24f), shape)
        .selectable(selected, role = Role.RadioButton, onClick = onClick),
        contentAlignment = Alignment.Center) {
        Text(label, Modifier.padding(horizontal = 3.dp, vertical = 10.dp),
            color = c.textPrimary, fontSize = 13.sp, fontWeight = FontWeight.SemiBold,
            textAlign = androidx.compose.ui.text.style.TextAlign.Center)
        if (selected) Box(Modifier.align(Alignment.BottomCenter).padding(bottom = 3.dp)
            .size(18.dp, 2.dp).background(c.gold))
    }
}

@Composable
internal fun NordicOptions(items: List<Pair<String,String>>, current: String, save: (String) -> Unit) {
    BoxWithConstraints(Modifier.fillMaxWidth()) {
        val room = maxWidth.value / LocalDensity.current.fontScale
        val columns = when {
            room < 158 -> 1
            room < 255 -> 2
            items.size == 4 -> if (room >= 332) 4 else 2
            else -> 3
        }
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            for (group in items.chunked(columns)) {
                Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min),
                    horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                    for ((key, label) in group) NordicChoice(label, key == current,
                        Modifier.weight(1f).fillMaxHeight()) { save(key) }
                }
            }
        }
    }
}

@Composable
internal fun NordicToggle(label: String, selected: Boolean, onChange: (Boolean) -> Unit) {
    val c = LauncherColors
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp)
        .toggleable(selected, role = Role.Switch, onValueChange = onChange),
        verticalAlignment = Alignment.CenterVertically) {
        Text(label, Modifier.weight(1f).padding(end = 12.dp), color = c.textPrimary)
        val shape = CutCornerShape(7.dp)
        Box(Modifier.size(48.dp, 25.dp).background(if (selected) c.crimson else c.navSurface, shape)
            .border(1.dp, if (selected) c.gold else c.textMuted, shape).padding(4.dp),
            contentAlignment = if (selected) Alignment.CenterEnd else Alignment.CenterStart) {
            Box(Modifier.size(16.dp).background(if (selected) c.gold else c.textMuted, CutCornerShape(5.dp)))
        }
    }
}
