# GD Easy Official Levels (`angelusd11.gdeasymod`)

Mod de **Geode `6.1.0`** (Geometry Dash `2.2091`) que reemplaza los niveles oficiales del juego por versiones fáciles en formato **`.gdlvl`** (exportados con Mega Hack o el exportador nativo de GD).

## Cómo añadir tus niveles `.gdlvl`

1. Copia tus archivos `.gdlvl` dentro de `resources/levels/`.
2. Puedes nombrarlos por **ID oficial** al inicio (recomendado) o con el **nombre del nivel oficial**:
   - `1.gdlvl`, `01_stereo_madness.gdlvl` o `Stereo Madness.gdlvl`
   - `14.gdlvl`, `14_clubstep.gdlvl` o `Clubstep Easy.gdlvl`

| ID | Nivel Oficial |
|----|---------------|
| `1` | Stereo Madness |
| `2` | Back On Track |
| `3` | Polargeist |
| `4` | Dry Out |
| `5` | Base After Base |
| `6` | Cant Let Go |
| `7` | Jumper |
| `8` | Time Machine |
| `9` | Cycles |
| `10` | xStep |
| `11` | Clutterfunk |
| `12` | Theory of Everything |
| `13` | Electroman Adventures |
| `14` | Clubstep |
| `15` | Electrodynamix |
| `16` | Hexagon Force |
| `17` | Blast Processing |
| `18` | Theory of Everything 2 |
| `19` | Geometrical Dominator |
| `20` | Deadlocked |
| `21` | Fingerdash |
| `22` | Dash |
| `5001` | The Tower |
| `5002` | The Sewers |
| `5003` | The Cellar |
| `5004` | The Secret Hollow |

## Cómo compilar e instalar

Si aún no vinculaste tu carpeta de Geometry Dash con Geode CLI, hazlo una sola vez con:

```powershell
geode config setup
```

Luego, cada vez que agregues o actualices archivos `.gdlvl` en `resources/levels/`, compila el paquete `.geode`:

```powershell
# Si ya configuraste tu perfil con `geode config setup` (instala automáticamente en GD):
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang -DGEODE_DONT_INSTALL_MODS=OFF
cmake --build build
```

O copia manualmente `build/angelusd11.gdeasymod.geode` dentro de la carpeta `<Geometry Dash>/geode/mods/`.

## Ajustes dentro del juego (Geode Mod Settings)

- **Enable Easy Levels** (`true` por defecto): Activa o desactiva el reemplazo de niveles oficiales en caliente (sin necesidad de reiniciar el juego).
- **Safe Mode (Protect Stats)** (`true` por defecto): Bloquea el guardado de porcentajes, tiempos/puntos de modo plataforma, estrellas, demonios, orbes, diamantes y monedas secretas mientras juegas un nivel oficial reemplazado.
- **Mark Replaced Level Names** (`true` por defecto): Muestra `[Easy]` junto al nombre de los niveles que tienen un `.gdlvl` activo cargado.
