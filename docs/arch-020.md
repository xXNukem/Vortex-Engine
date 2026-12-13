# ARCH-020 · Sistemas opcionales para un tercer juego

Este documento conserva las rutas y los recuentos de ARCH-020. La [matriz de ARCH-021](arch-021.md) recoge los sistemas actuales, las pruebas con varios emisores y los límites de la validación.

La habitación C++17 funciona con geometría, imágenes y PCM sintéticos. La primera compilación frente al paquete anterior mostró que faltaba el ejecutor público de movimiento. Las dos regresiones de ARCH-019C se reprodujeron antes de corregirlas. La autoridad de aceptación reside en [VORTEX-ARCH-001, ARCH-013](architecture-contract.md#third-game-acceptance-arch-020).

## Reproducir la habitación

Desde VortexEngine se necesitan CMake, un compilador C++17 y Python 3.9 o posterior.

```sh
python3 tools/check_room.py
python3 tools/check_room.py --metal --frames /tmp/vortex-room
```

El primer comando instala Core, CPU y Audio en un prefijo temporal limpio. El segundo requiere macOS, SDL3 y Metal y guarda `frame-0.ppm` a `frame-17.ppm`. El cliente se configura fuera del repositorio con `find_package(Vortex CONFIG REQUIRED)`. También admite ejecución directa como `room vertical` o `room lateral /tmp/frame- metal`. Sin prefijo de imagen imprime los 18 instantes sin dibujar. El programa y las pruebas tienen ejecutables distintos. [Cliente](../examples/room/main.cpp) · [escenario](../examples/room/room.h) · [oráculos](../examples/room/light_reference.h) · [verificador](../tools/check_room.py).

El verificador contrasta el manifiesto con el árbol elegido, las cabeceras instaladas y el contrato. Inspecciona los artefactos enlazados, los informes del compilador y la ejecución efectiva de los casos obligatorios en CTest. Introduce dos fallos controlados en el directorio temporal, una huella incorrecta y una cabecera privada incluida por una unidad compilada. Ambos deben ser rechazados antes de certificar el cliente limpio. En la validación también se rechazó una instalación cuyo árbol había cambiado después de configurar CMake. La repetición desde un directorio nuevo validó la huella final. La etiqueta `portable` cubre 12 casos y `metal` añade el caso de lectura del dispositivo.

## Revisión por sistema

Autorrevisión de las llamadas reales. Los nombres de pruebas de la última columna son ejecutables o casos de CTest. El veredicto se refiere al recorrido y a la configuración indicada.

| Sistema y resultado externo | API pública | Consumidores de producción | Trabajo eliminado | Política que conserva el título | Compatibilidad y veredicto |
|---|---|---|---|---|---|
| Puertas. Dos hojas comienzan en 4, llegan a 32 tras siete pulsos, retienen el paso por proximidad y vuelven a bloquear en 28. Inversión continua y cobertura lateral y vertical hasta el último texel. | `OpeningGroups`, `SlidingOpening`, `OpeningGeometry`, `openingSplit`, `OpeningImage`, `prepareOpeningSurfaces` | WoE `LevelDoors`, `maintain_actor_link`, `LevelPanels::prepare`. Extremis `DoorControl::updateDoors/requestEnemyDoors/constrainPlayer`, escena de rayos, consultas de impacto. | Recorrido de enlaces, avance/publicación por hoja, barreras y segmentos móviles, muestreo indexado y transferencia de fase a las imágenes. | A9, llaves, permisos, referencias a paneles pasivos, aritmética de palabras, fases 60/90 y umbrales de proximidad. La geometría de sector lee `connectionStates`. | `room_lateral/vertical`, `room_effects`, `doors_dos_50_51`, `doors_dos_collision`, `dos_door_states`, `door_interaction_collision`. **COMPLIANT** |
| Actores. El segundo actor pierde la celda disputada. El veto diagonal conserva el origen. En sectores se verifica el cruce, la corrección por objeto y la localización final. | `ActorGrid`, `GridMoveResult`, `moveChannels`, `resolvePassages`, `moveInRegions`, `advanceTimedMotion`, `advanceSampledFrames` | WoE `step_actor/place_actor/update_actor`, `PlayerMotion::Stepper`, `Level::sample_animations`. Extremis `enemies::System::move/update`, `displace5`, control de jugador y colisión OBJET. | Repeticiones, orden de ejes y deriva, actualización de ocupación, barrido y segunda localización, intervalos entre decisiones, fase por intento/desplazamiento o muestreo previo. | IA, intención, reintento tras solicitar una puerta, orden nativo de despacho, distancias, giro y redondeo de registros. WoE presta la tabla de ocupación y publica la posición en el registro del actor. | `room_combined/regions`, `actor_motion_dos`, `actor_decisions_dos`, `player_motion_collision`, `original_enemies`, `player_movement`. **COMPLIANT** |
| Iluminación. Base 10, fila central `[10,90,210,90,10]` con paso 7. El movimiento y el apagado alteran únicamente las zonas previstas de paredes, suelo, techo y sprites. | `CellLight`, `prepareIndexedLightGrid`, `IndexedLightField`, `advanceFrameTracks`, `firstSquareEmitter`, `first_person::View` | WoE `CombatLighting`, `Level::prepare_lighting/scene_light` desde paredes, planos, paneles y actores. Extremis conserva la búsqueda de lámpara y el tinte de `ambient_effects`. La escena estándar admite el emisor opcional. | Reconstrucción del campo por consumidor, vecindad por emisor, recorridos de programas y aplicación manual del emisor en los pases estándar. La revisión de proyectiles invalida el campo al cambiar. Rayos, sonar y planos lo preparan antes de lanzar sus trabajadores, incluso si el sonar es el primer lector del instante. | A0, DAC, LUT por profundidad, máscaras de azar y tinte global de Extremis. Seleccionar una tabla sigue siendo política. El movimiento de la luz conserva los recursos de textura. | `room_lighting`, `room_metal`, `combat_lighting_cpu_dos/metal`, `ambient_effects`. Oráculos independientes de escena RGB e indexada, incluidos los dos billboards proyectados con su material compartido. **COMPLIANT** |
| Navegación y vecindades. A→B en 0,2, B→A en 0,5 y A→B en 0,8. El último cruce puede bloquear. Recorte en bordes y salida temprana comprobados. | `blockedAlongSegment`, `nextWaypoint`, `anyNeighbor` | Extremis `blockedBeyond`, `waypoint` en los grafos de sectores y polígonos. WoE `Level::find_occupant`, `Sonar::update`, `LevelSprites::visible` y publicación de luz. | Límite incorrecto de visitas por número de regiones, búsqueda repetida del siguiente enlace, bucles de cuadrados recortados. | Orden y empates de recursos, distancia Chebyshev, radio, inclusión del centro y consumo de azar por visita. | `room_navigation/neighborhoods`, `vortex_simulation_mechanisms`, `sonar_dos`, `original_enemies`. **COMPLIANT** |
| Secuencias y materiales animados. La terminación con tolerancia produce verdadero, falso, falso y puede reiniciarse. Los ciclos conservan restos y extremos. | `FramePlayback`, `FrameSequence`, `FractionalFrames`, `FixedFrameClock`, `rotateImageColumns` | WoE `HudSession::advance`, reproducción de paneles y `CampaignPresentation::tick`. Extremis lanzadera, introducción, final, comunicación, imágenes OBJET, decoraciones, paredes, animación de objetos y armas. | Contadores fraccionales y reinicios manuales, selección de extremos repetidos o reflejados, rotación por columnas y muestreo escalonado. | Guiones, eventos, frecuencia PIT/retrace, secuencias de recursos, puertas modales y selección de fase. | `room_timing/navigation`, `hud_script_session`, `original_shuttle`, `original_ending`, `animated_wall_textures`, `decorative_sprites`. **COMPLIANT** |
| Escena, cámara, materiales y GPU. La misma escena alimenta CPU y Metal. Cambio de catálogo, redimensionado y recuperación después de fallar entre los pases indexados. | `standardProjection`, `IndexedColumns`, `IndexedPanels`, `renderGridPlanes`, `gpu::SceneMaterials`, `gpu::IndexedGridScene`, `PreparedSpanScene`, `createFrameTexture`, `FrameReadback` | WoE `LevelRenderer::State::prepare_scene/prepare_columns`, `LevelPanels`, `GpuScene`, planos y paredes. Extremis `prepareRayScene`, `GpuView::world/present` y compositor estándar. El mismo `SceneStyle::wallMaterial` resuelve impactos en CPU y GPU. | Dos preparaciones de paredes/columnas, ordenación e intercalado de paneles y actores, recorte por profundidad, catálogos GPU estándar e indexado, sincronización de bancos por revisión y creación manual de la textura de presentación. | Tablas de proyección, prioridad DOS a igual profundidad, selección de secciones visibles, techo con clave y tipos de material. El backend gestiona comandos, residencia y reintento. | `room_metal`, `room_effects`, `vortex_scene_residency`, `panels_reference`, `gpu_level_reference`, `original_frame_cpu/gpu`. **COMPLIANT** en CPU/Metal. |
| HUD y 2D. Mover y ocultar dos capas transparentes reproduce la recomposición completa. Repetir el estado evita redibujar el contenido. | `IndexedLayers::set/hide/repaint`, `composeIndexed`, `IndexedMaterial::writeChannels` | WoE `HudInstruments`, fondo, marco y armas. Extremis usa composición inmediata en el HUD y las transferencias de paleta en las presentaciones, interacciones y avisos. | Seguimiento de rectángulos, restauración del fondo, recorte y recomposición ordenada de parches e iteración de píxeles para las transferencias de color. | Contenido, disposición, prioridades, clave transparente, máscara de arma y LUT originales. El HUD inmediato de Extremis consume el compositor de overlay. | `room_layers`, `hud_instrument_updates`, `hud_dos_captures`, `original_hud_gpu_presentation`. **COMPLIANT** |
| Audio, entrada y presentación. Sustituir un canal conserva el cursor del otro. Saturación, pérdida de foco, reanudación sin salto y un solo dibujo tras un retraso. | `audio::ChannelPair`, `Mixer`, `OutputStream::control`, `SDLInput`, `WindowClock`, `ActiveClock` | Extremis `CinematicVoiceStream` en introducción/final, `ShuttleAudio`, comunicación y ascensor. WoE usa entrada SDL y contadores PIT. Su audio sigue pendiente de IM-028. La mezcla, la reproducción y las colas se ejercitan en Extremis y en las pruebas de Vortex. | Mezcla de voces cinematográficas, bloqueo para lotes de órdenes, estado de teclas modal y ajuste de tiempo por foco. | Teclas, efectos, permisos de salto y secuencia de cues. El ascensor exige una presentación por paso, la lanzadera permite recuperación de intervalos. | `room_audio/timing`, `vortex_input_sdl`, `vortex_audio_sdl`, `play_input`, `original_audio`, `original_elevator`. **COMPLIANT** |
| Proyectiles, partículas, marcas y recursos. Un impacto termina el vuelo, libera la plaza y puede dejar una marca que sigue una hoja al cerrar y abrir. | `advanceFlights`, `ProjectileSlots::advanceRays`, `ParticleScene`, `traceOpeningWorld`, `openingMarkPose`, `IndexedStarfield` | WoE `Projectiles::advance` y publicación de sprites/luz. Extremis armas, `enemies::System`, `enhanced_gore`, intro y lanzadera. Transición de nivel y reemplazo de bancos en ambos juegos. | Subpasos de vuelo, avance de plazas y retiro, sincronización de sprites de partículas, búsqueda de la superficie de impacto y conversión a coordenadas de la hoja. | Daño, tipos de munición, acuse de primera presentación, semillas, materiales y activación del efecto. Vortex retiene los recursos de presentación hasta su sustitución válida o liberación. | `room_effects`, `projectiles_cpu_dos/metal`, `equipped_weapon_fire`, `vortex_effect_attachments`, `vortex_enhanced_gore`, `level_transition_lifetime_metal`. **COMPLIANT** |

El caso conjunto sigue al actor desde el bloqueo hasta después del cierre. Contrasta ocupación, contacto, permiso de paso, fase visible y posición del emisor en los 18 instantes, con cero, uno y tres dibujos por instante. Compara los 36 fotogramas de las dos variantes, completos, en CPU y Metal. Las comprobaciones de color usan además una referencia geométrica independiente. [Secuencia y pruebas](../examples/room/cases.cpp) · [captura Metal](../examples/room/metal.cpp).

## Procedencia, límites y reanudación

El motor seleccionado es el árbol hermano `VortexEngine` en `66364309690b81bf2638a5042f81856627f6c750`. WoE parte de `280629abc8adf5cfdc2cfd09504e3d26bff9819e` y Extremis de `f1dd7551b11450329d887ffb17b82db8f7582948`. Los tres tenían cambios locales relativos a la reutilización. Los cmake de juego se probaron con `FETCHCONTENT_SOURCE_DIR_VORTEX` y `EXTREMIS_VORTEX_SOURCE_DIR` apuntando al mismo checkout. El pin de WoE y el gitlink de Extremis (`da31a9459618b1aa13149102e6edba7ba417cd04`) conservan sus revisiones. Para compilar estas modificaciones es necesario seleccionar el hermano actualizado o, en Extremis, su paquete instalado. Los respaldos y las instrucciones privadas del submódulo son anteriores al encargo.

El criterio y su historial están en el contrato seleccionado. Las entradas versionadas de los dos juegos lo enlazan. Las skills siguen remitiendo al contrato. La decisión cubre ampliaciones compatibles en los propietarios actuales. El runtime completo y el editor conservan hitos propios.

Para ampliar un sistema, partir de la fila correspondiente, extender su caso instalado con el resultado esperado y revisar las llamadas de producción citadas, incluidos callbacks y plantillas. El control de procedencia se ejecuta en `vortex_installed_room` y `vortex_installed_room_metal`. Cuando cambie el borde entre propietarios, repetir los casos de ambos consumidores y las configuraciones afectadas.

**INSUFFICIENT EVIDENCE** para la equivalencia física de la salida sonora, la ejecución de Direct3D/Vulkan en sus plataformas y la semilla DOS de las estrellas de la introducción y lanzadera. El port conserva su generador determinista documentado. Para contrastar Direct3D, el punto de reanudación es una máquina Windows con SDL GPU y las referencias de imagen de los pases estándar. Para el azar original se necesita una traza del generador DOS. Las pruebas actuales miden PCM, foco y relojes con entradas controladas. ARCH-019C recibió **REQUIRES CORRECTION** al reproducir ambos fallos y **COMPLIANT** después de incorporar los casos de regresión. Ningún hallazgo requirió **REQUIRES STRUCTURAL DECISION**. Los recorridos de la tabla se resolvieron dentro de sus propietarios.

La huella SHA-256 verificada del manifiesto instalado es `372fee5ee5282d5fc592881b1d772d7f6bda8b5604ed04b73f473bdb748cae33`. Las capturas previas de llegada al nivel 23 usadas por Extremis tienen SHA-256 `ff1f27788c78b85c22ae5476ee5ba323b1b45cf301057e6051757914f9988b2b` para CPU y `3e831388a767ce85326ddcd25bfd083ed54ca4688eea517b1ef84162e9332cbc` para GPU. Cada backend coteja todos los píxeles RGB con su captura de 1920 × 1200. El lector de fotogramas de las referencias de WoE conserva su implementación independiente. WoE contrasta 30 combinaciones de pose, escala y sombreado entre CPU y Metal, además de los casos DOS.

## Matriz de validación

Todas las configuraciones usan C++17 en macOS ARM64. Los recuentos corresponden a casos por configuración.

| Proyecto | Configuración | CTest |
|---|---|---|
| Cliente externo | Instalación sin SDL / instalación con Metal | 12 / 13 |
| Vortex | Release portátil sin SDL, Debug Metal, Release Metal | 22 / 30 / 30 |
| Wrath of Earth | Release sin GPU, Debug Metal, Release Metal | 63 / 77 / 77 |
| In Extremis | Release sin GPU, Debug Metal, Release Metal | 70 / 77 / 77 |
| In Extremis | Release con el paquete instalado del hermano, CPU y Metal con datos originales | 49 |

Los casos duales de WoE hacen explícita la inicialización de vídeo. Solicitar Metal en el ejecutable construido solo con CPU devuelve error. Las referencias de ambos juegos, los respaldos y el submódulo se conservaron. Se verificaron los enlaces de instrucciones, el estado del índice y `git diff --check` en los tres árboles.

En la llegada al nivel 23 de Extremis se ejecutaron el binario Release previo del 7 de diciembre y el actual en orden alterno. Tres pares por backend, 12 fotogramas de calentamiento y 45 medidos por ejecución. Las medianas de los tiempos totales p50/p95 fueron 8,278/9,062 ms antes y 8,303/9,040 ms ahora en CPU, y 7,917/9,088 ms antes y 7,943/9,117 ms ahora en Metal. Cada ejecución verificó de nuevo su captura original. Estas mediciones cubren esa escena y configuración.

## Archivos modificados

Relación de archivos nuevos o editados en este encargo. Algunos ya tenían cambios locales. Los demás cambios anteriores pueden verse por separado en el estado de cada repositorio.

<details><summary>VortexEngine</summary>

- `AGENTS.md`, `CMakeLists.txt`, `README.md`.
- `cmake/` — `VortexConfig.cmake.in`.
- `docs/` — `arch-020.md`, `architecture-contract.md`, `architecture.md`.
- `examples/room/` — `CMakeLists.txt`, `cases.cpp`, `indexed_scene.h`, `light_reference.h`, `light_scene.h`, `main.cpp`, `mechanism_cases.h`, `metal.cpp`, `metal_view.h`, `room.h`, `room_view.h`.
- `include/vortex/audio/` — `channel_pair.h`, `mixer.h`, `sdl_player.h`.
- `include/vortex/core/` — `frame_sequence.h`, `rational_time.h`.
- `include/vortex/core/geometry/` — `box_contact.h`, `neighborhood.h`, `opening_geometry.h`, `opening_groups.h`.
- `include/vortex/core/graphics/` — `cell_light.h`, `frame_operations.h`, `indexed_layers.h`, `indexed_light_grid.h`, `indexed_material.h`.
- `include/vortex/effects/` — `indexed_starfield.h`, `particle_visuals.h`, `surface_query.h`.
- `include/vortex/gpu/` — `frame_readback.h`, `indexed_grid_scene.h`, `prepared_span_scene.h`, `scene_materials.h`.
- `include/vortex/input/` — `sdl_input.h`.
- `include/vortex/render/first_person/` — `indexed_columns.h`, `scene_renderer.h`.
- `include/vortex/render/first_person/planes/` — `plane_renderer.h`.
- `include/vortex/render/first_person/raycast/` — `raycast_geometry.h`.
- `include/vortex/render/first_person/sprites/` — `image_edits.h`, `indexed_billboards.h`, `indexed_panels.h`, `sprite_renderer.h`.
- `include/vortex/render/first_person/walls/` — `wall_raster.h`.
- `include/vortex/world/` — `actor_motion.h`, `navigation.h`.
- `src/vortex/` — `CMakeLists.txt`.
- `src/vortex/gpu/` — `planes.cpp`, `planes.hlsl`, `planes.metal`, `scene_renderer.cpp`, `sprites.cpp`, `sprites.hlsl`, `walls.cpp`.
- `src/vortex/render/first_person/planes/` — `plane_renderer.cpp`.
- `src/vortex/render/first_person/` — `scene_renderer.cpp`.
- `src/vortex/render/first_person/sprites/` — `indexed_billboards.cpp`, `sprite_renderer.cpp`.
- `src/vortex/render/first_person/walls/` — `wall_raster.cpp`.
- `tests/vortex/` — `input_sdl.cpp`, `overlay_faults.cpp`, `overlay_faults.h`, `scene_residency.cpp`, `simulation_mechanisms.cpp`.
- `tools/` — `check_room.py`.

</details>

<details><summary>WrathOfEarthRE</summary>

- `cmake/` — `Vortex.cmake`.
- `docs/integration/` — `implementation.md`.
- `src/app/` — `campaign_presentation.cpp`, `campaign_presentation.h`, `hud_session.cpp`, `hud_session.h`.
- `src/integration/` — `gpu_scene.cpp`, `gpu_scene.h`.
- `src/player/` — `collision.cpp`, `collision.h`, `player_motion.cpp`, `player_motion.h`, `projectiles.cpp`, `sonar.cpp`.
- `src/render/` — `hud_instruments.cpp`, `hud_instruments.h`, `level_renderer.cpp`.
- `src/render/panels/` — `level_panels.cpp`, `level_panels.h`.
- `src/render/planes/` — `horizontal_planes.cpp`.
- `src/render/sprites/` — `level_sprites.cpp`, `sprite_raster.cpp`, `sprite_raster.h`.
- `src/render/walls/` — `primary_walls.cpp`, `secondary_faces.cpp`, `secondary_faces.h`, `wall_pass.h`.
- `src/world/` — `actor_motion.cpp`, `doors.cpp`, `doors.h`, `level.cpp`, `level.h`, `projectiles.cpp`, `projectiles.h`.
- `tests/` — `campaign_endings.cpp`, `combat_lighting.cpp`, `first_person_weapon.cpp`, `inventory_hud.cpp`, `item_actions.cpp`, `primary_walls.cpp`, `projectiles.cpp`, `test_video.h`, `weapon_hud.cpp`.

</details>

<details><summary>InExtremisPort</summary>

- `AGENTS.md`, `CMakeLists.txt`.
- `docs/` — `README.md`.
- `include/extremis/cinematics/` — `original_intro.h`, `original_shuttle.h`.
- `include/extremis/gameplay/enemies/` — `enemy_system.h`.
- `include/extremis/world/` — `door_control.h`.
- `include/platform/sdl/audio/` — `cinematic_voice_stream.h`, `cinematic_voice_stream.tpp`.
- `src/app/` — `CMakeLists.txt`.
- `src/app/session/` — `shuttle_prompt.cpp`.
- `src/extremis/cinematics/` — `CMakeLists.txt`, `level22_communication.cpp`, `level22_communication_player.cpp`, `original_elevator.cpp`, `original_elevator_player.cpp`, `original_ending.cpp`, `original_ending_player.cpp`, `original_intro.cpp`, `original_intro_player.cpp`, `original_presentation.cpp`, `original_shuttle.cpp`, `original_shuttle_player.cpp`, `player_death.cpp`.
- `src/extremis/gameplay/enemies/` — `enemy_mons5.cpp`, `enemy_navigation.cpp`, `enemy_system.cpp`, `enhanced_gore.cpp`.
- `src/extremis/gameplay/player/` — `player_control.cpp`.
- `src/extremis/render/first_person/presentation/` — `gpu_view.cpp`, `gpu_view.h`.
- `src/extremis/render/first_person/scene/` — `ray_scene.cpp`.
- `src/extremis/render/first_person/sprites/` — `sprite_scene.cpp`.
- `src/extremis/ui/` — `ambient_effects.cpp`, `interaction_animation.cpp`.
- `src/extremis/world/` — `door_control.cpp`, `objet_collision.cpp`.
- `src/platform/sdl/audio/` — `cinematic_voice_stream.cpp`.

</details>
