package ro.cobrabm.fexdroid;

import android.content.Context;
import java.util.Map;
import java.util.LinkedHashMap;
import java.util.Locale;

/** English/Portuguese strings for the Android in-game drawer and dialogs. */
final class UiText {
    private static final Map<String,String> PT = new LinkedHashMap<>();
    private static final Map<String,String> ES=new LinkedHashMap<>();
    static {
        PT.put("Diagnostics", "Diagnóstico");
        PT.put("Session", "Sessão");
        PT.put("Shadows", "Sombras");
        PT.put("All shadows", "Todas as sombras");
        PT.put("Sun only", "Só sol");
        PT.put("Cull invisible draws", "Descartar desenhos invisíveis");
        PT.put("Cull models outside the camera", "Descartar modelos fora da câmera");
        PT.put("Visibility", "Visibilidade");
        PT.put("Texture filter cap", "Limite do filtro de texturas");
        PT.put("Anisotropic filtering", "Filtragem anisotrópica");
        PT.put("Game default", "Padrão do jogo");
        PT.put("Swipe left or press A to return", "Deslize para a esquerda ou pressione A para voltar");
        PT.put("Game", "Jogo");
        PT.put("Resume game", "Continuar jogo");
        PT.put("Restart game", "Reiniciar jogo");
        PT.put("Unsaved progress is lost", "O progresso não salvo será perdido");
        PT.put("Restart God of War (2018)?", "Reiniciar God of War (2018)?");
        PT.put("Any unsaved progress will be lost.", "Todo progresso não salvo será perdido.");
        PT.put("Cancel", "Cancelar");
        PT.put("Restart", "Reiniciar");
        PT.put("Graphics", "Gráficos");
        PT.put("Graphics settings", "Configurações gráficas");
        PT.put("Controls", "Controles");
        PT.put("Swap Square/Triangle", "Trocar Quadrado/Triângulo");
        PT.put("On-screen controller", "Controle na tela");
        PT.put("Edit controller layout", "Editar layout dos controles");
        PT.put("Drag and resize the buttons", "Arraste e redimensione os botões");
        PT.put("Reset controller layout", "Restaurar layout dos controles");
        PT.put("Quit game", "Sair do jogo");
        PT.put("Quit God of War (2018)?", "Sair de God of War (2018)?");
        PT.put("Quit", "Sair");
        PT.put("God of War (2018) for Android", "God of War (2018) para Android");
        PT.put("Restarting God of War (2018)…", "Reiniciando God of War (2018)…");
        PT.put("Starting God of War (2018)…", "Iniciando God of War (2018)…");
        PT.put("No upscaling", "Sem ampliação");
        PT.put("no FPS limit", "sem limite de FPS");
        PT.put(" FPS limit", " FPS de limite");
        PT.put("Off", "Desativado");
        PT.put("On", "Ativado");
        PT.put("Startup black screen fix", "Correção de tela preta ao iniciar");
        PT.put("Texture corruption fix", "Correção de texturas corrompidas");
        PT.put("OFF keeps the original arena. Texture errors or crashes may occur, especially at higher resolutions. Requires restart.", "Desativado mantém a arena original. Podem ocorrer erros de textura ou falhas, especialmente em resoluções maiores. Requer reiniciar.");
        PT.put("Render resolution", "Resolução de renderização");
        PT.put("Choose the game rendering resolution. Changes apply after restart.", "Escolha a resolução de renderização. As alterações são aplicadas após reiniciar.");
        PT.put("Image", "Imagem");
        PT.put("Sharpening", "Nitidez");
        PT.put("Sharpness: ", "Nitidez: ");
        PT.put("Show FPS", "Mostrar FPS");
        PT.put("Game effects", "Efeitos do jogo");
        PT.put("Disable dynamic shadows", "Desativar sombras dinâmicas");
        PT.put("FPS limit", "Limite de FPS");
        PT.put("Unlimited", "Sem limite");
        PT.put("30 (the game's own)", "30 (original do jogo)");
        PT.put("Above 30 uses the community frame-rate patch (game timing follows the real frame time).", "Acima de 30 utiliza o patch de taxa de quadros da comunidade; o tempo do jogo acompanha o tempo real entre quadros.");
        PT.put("Apply & restart", "Aplicar e reiniciar");
        PT.put("Apply", "Aplicar");
        PT.put("The settings could not be saved.", "Não foi possível salvar as configurações.");
        PT.put("Frames", "Quadros");
        PT.put("2× frames", "2× quadros");
        PT.put("3× frames", "3× quadros");
        PT.put("4× frames", "4× quadros");
        PT.put("Flow scale", "Escala do fluxo");
        PT.put("Performance mode", "Modo de desempenho");
        PT.put("1.0 (best quality)", "1.0 (melhor qualidade)");
        PT.put("0.25 (fastest)", "0.25 (mais rápido)");
        PT.put("Game settings", "Configurações do jogo");
        PT.put("Cheats", "Trapaças");
        PT.put("Cheats applied", "Trapaças aplicadas");
        PT.put("The cheats could not be saved", "Não foi possível salvar as trapaças");
        PT.put("Skip the online/offline screen", "Pular tela online/offline");
        PT.put("Start straight at the main menu, offline (there is no PSN here)", "Iniciar diretamente no menu principal offline");
        PT.put("Skip startup intros", "Pular introduções");
        PT.put("The logos and intro movie at start", "Logotipos e vídeo de introdução");
        PT.put("Free camera", "Câmera livre");
        PT.put("Toggle it with Cross + L3", "Alternar com X + L3");
        PT.put("Debug menu", "Menu de depuração");
        PT.put("The game's own debug menu; needs its font files", "Menu de depuração do jogo; requer os arquivos de fonte");
        PT.put("Infinite health", "Vida infinita");
        PT.put("Your HP refills to full every frame", "A vida é restaurada a cada quadro");
        PT.put("These are patches to the game: Apply restarts it (unsaved progress is lost).", "Aplicar os patches reinicia o jogo; o progresso não salvo será perdido.");
        PT.put("Open game menu", "Abrir menu do jogo");
        PT.put("Controller style","Estilo de controle");ES.put("Controller style","Estilo de control");
        PT.put("Action","Ação"); ES.put("Action","Acción");
        PT.put("Classic","Clássico"); ES.put("Classic","Clásico");
        PT.put("Game menu", "Menu do jogo"); ES.put("Game menu", "Menú del juego");
        PT.put("Display and controls", "Imagem e controles"); ES.put("Display and controls", "Imagen y controles");
        PT.put("Performance HUD", "HUD de desempenho"); ES.put("Performance HUD", "HUD de rendimiento");
        PT.put("Compact", "Compacta"); ES.put("Compact", "Compacta");
        PT.put("Full", "Completa"); ES.put("Full", "Completa");
        PT.put("FPS only", "Somente FPS"); ES.put("FPS only", "Solo FPS");
        PT.put("Launcher and exit", "Launcher e saída"); ES.put("Launcher and exit", "Inicio y salida");
        PT.put("Temporary states", "Estados temporários"); ES.put("Temporary states", "Estados temporales");
        PT.put("Transparency", "Transparência"); ES.put("Transparency", "Transparencia");
        PT.put("Back", "Voltar"); ES.put("Back", "Volver");
        PT.put("Battery", "Bateria"); ES.put("Battery", "Batería");
        PT.put("Output resolution", "Resolução de saída"); ES.put("Output resolution", "Resolución de salida");
        PT.put("Quality", "Qualidade"); ES.put("Quality", "Calidad");
        PT.put("Performance", "Desempenho"); ES.put("Performance", "Rendimiento");
        PT.put("Ultra Quality", "Ultra qualidade"); ES.put("Ultra Quality", "Calidad ultra");
        PT.put("Vertex", "Vértices"); ES.put("Vertex", "Vértices");
        PT.put("Vertex + fragment", "Vértices e fragmentos"); ES.put("Vertex + fragment", "Vértices y fragmentos");
        PT.put("Sun only", "Somente sol"); ES.put("Sun only", "Solo sol");
        PT.put("Swap Square/Triangle", "Inverter □ e △"); ES.put("Swap Square/Triangle", "Intercambiar □ y △");
        PT.put("Resume game", "Continuar jogo"); ES.put("Resume game", "Continuar partida");
        PT.put("Controls", "Controles"); ES.put("Controls", "Controles");
        PT.put("Diagnostics", "Diagnóstico"); ES.put("Diagnostics", "Diagnóstico");
        PT.put("Session", "Sessão"); ES.put("Session", "Sesión");
        PT.put("Graphics settings", "Gráficos"); ES.put("Graphics settings", "Gráficos");
        PT.put("Show FPS", "Mostrar FPS"); ES.put("Show FPS", "Mostrar FPS");
        PT.put("FPS limit", "Limite de FPS"); ES.put("FPS limit", "Límite de FPS");
        PT.put("Shadows", "Sombras"); ES.put("Shadows", "Sombras");
        PT.put("On-screen controller", "Controle na tela"); ES.put("On-screen controller", "Control en pantalla");
        PT.put("Restart game", "Reiniciar jogo"); ES.put("Restart game", "Reiniciar juego");
        PT.put("Quit game", "Encerrar jogo"); ES.put("Quit game", "Salir del juego");
        PT.put("Apply & restart", "Aplicar e reiniciar"); ES.put("Apply & restart", "Aplicar y reiniciar");
        PT.put("Edit controller layout", "Editar posição e tamanho"); ES.put("Edit controller layout", "Editar posición y tamaño");
        PT.put("Reset controller layout", "Restaurar layout"); ES.put("Reset controller layout", "Restablecer controles");
        PT.put("Off", "Desativado"); ES.put("Off", "Desactivado");
        PT.put("On", "Ativado"); ES.put("On", "Activado");
        PT.put("Game default", "Padrão do jogo"); ES.put("Game default", "Predeterminado");
        PT.put("All shadows", "Todas as sombras"); ES.put("All shadows", "Todas las sombras");
        PT.put("Cancel", "Cancelar"); ES.put("Cancel", "Cancelar");
        PT.put("Texture filter cap", "Limite de filtragem"); ES.put("Texture filter cap", "Límite de filtrado");
    }
    static boolean portuguese(Context context) {
        return "pt".equals(context.getResources().getConfiguration().getLocales().get(0).getLanguage());
    }
    static String gameLanguage(Context context) {
        return com.gow3.android.data.LanguageManager.gameLanguage(context);
    }
    static String get(Context context, String text) {
        if (text == null) return null;
        String lang=context.getResources().getConfiguration().getLocales().get(0).getLanguage();
        if ("es".equals(lang)) return ES.getOrDefault(text,text);
        if (!portuguese(context)) return text;
        String translated = PT.get(text);
        if (translated != null) return translated;
        for (Map.Entry<String,String> entry : PT.entrySet()) {
            if (text.equals(entry.getKey().toUpperCase(Locale.ROOT)))
                return entry.getValue().toUpperCase(new Locale("pt", "BR"));
        }
        // Dynamic subtitles retain their numbers and version identifiers.
        for (String key : new String[]{"God of War (2018) for Android", "No upscaling", "no FPS limit", " FPS limit", "Sharpness: "})
            text = text.replace(key, PT.get(key));
        return text;
    }
    private UiText() {}
}
