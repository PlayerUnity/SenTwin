# User-supplied Editor icons (2026-10-19)

Source: the user's desktop folder `新建文件夹`, supplied as their own
Infernux-inspired artwork with an explicit request to integrate it. These are
not copied from the local Infernux repository. Original PNG bytes are retained.
This records the user's integration authorization, not an independently audited
third-party license or permission to relicense the artwork. Obtain any necessary
ownership/redistribution confirmation before external commercial distribution.

Runtime lookup is `EditorRuntimeContext.icon_root/custom`, never the desktop or
working directory. Editor installation already copies assets/editor recursively.
No Scene UUID, asset serialization format, Hub branding or Player resources change.

## Connected locations

- Project fallback icons: model_3d, script_c#, font, readme, shader_frag/vert/hlsl.
  Real model/material/texture preview thumbnails retain priority.
- Scene tools: tool_move, tool_rotate, tool_scale. Existing input and tooltips stay.
- Hierarchy: model_3d, model_expand_open/closed, component_camera/light/uicanvas,
  ui_image/text/button. Source-node read-only lock glyph remains unchanged.
- Inspector headers: component_transform, camera, light, meshrenderer, script,
  boxcollider, spherecollider, rigidbody, uicanvas, uiimage, uitext, uibutton;
  Model reuses model_3d. UIRect has no supplied matching icon and retains text.

## Supplied but no matching implemented component

component_audiolistener, component_audiosource, component_capsulecollider,
component_meshcollider, component_skeletalanimator, component_skinnedmeshrenderer,
component_spiritanimator (source spelling retained), component_spriterenderer.
No fake component entries are added. component_collider is generic artwork;
existing concrete Box/Sphere use their own icons, not a new generic component.

## Reserved artwork, not claimed as visibly replaced

gizmo_camera/light: no corresponding existing billboard image slot was found.
tool_none: arrow/selection artwork is not a hand/pan tool replacement.
plus/minus/remove/picker: existing text controls retain their precise hit regions
and labels; not blindly replaced globally. warning is registered as an optional
asset fallback, not substituted for all Console severity symbols.
No supplied folder, material, texture, Scene, Prefab, play, pause or step artwork:
existing vectors/real previews remain.

## Lifetime and fallback

PNG decoding runs once at ImGui initialization, bounded to 1 MiB and 256x256 per
registered image. A single immutable 1024x1024 RGBA editor atlas (4 MiB) is
registered through ImGui's user texture API; its existing Vulkan backend handles
upload and destruction after the normal Editor shutdown GPU barrier. This is not
a project/runtime texture cache. Font/CJK atlas repacking cannot invalidate icon
UVs recorded earlier in the frame. Missing/invalid PNGs fall back to old vectors.
Unregister/reset on shutdown prevents reuse across Editor ImGui contexts. No
per-frame file I/O, image decoding or GPU texture creation.

## Original SHA-256

Verification: SenTwinEditor Debug built; HierarchyPresentation, HierarchyInteraction,
EditorTheme and AssetGridLayout CTest passed (4/4). Final independent AK117 project
startup loaded 35/35 registered images with Validation enabled; actual Project
README artwork rendered with original colors, model thumbnails retained priority,
Hierarchy and Inspector icon slots observed. The temporary independent Markdown
probe was removed after testing; no Scene was saved. Not all component headers,
DPI levels or packaged Release layout were manually checked. Thin 128/160px source
line art can lose clarity at 14–16px; dedicated small-size artwork is recommended.

```text
834A1DB034C082F62FA2D918B4BD948F716ADE32C8D11E4529B331CBF79F2F5C  font.png
DB4546D6A21417CBE4CF53CD1522B404433F5FE620986F68712CF2FE7D3A3EC1  gizmo_camera.png
26DE9A55E0DD1B462A16EC9CC6C494633AC729C2DD57384E86B4809C25A88D07  gizmo_light.png
7420472875BC53035994F6435DC8EBA3AD206B36AD09C17AF0E56BC2411916AE  minus.png
E6D362C0686C65824F8F472F9CCCCDDB339BE15401AB52A7CE4FDE309B680741  model_3d.png
AB1690C7E7230DDC0F8DBDB3943DBC16C0124781F015BE0DE10E1A56D33786FE  model_expand_closed.png
D7E6051824ACCAB548FE5D32A70D01D1E66935050E44AEF381F1D51734E2E832  model_expand_open.png
540271468AE6F8D905DE4BA02E017CBCC067974134547248659053BF14AC7A1C  picker.png
3A28D00FC95446CDDC934AF482E19C807EF7B222E35D04005656CC5FC96C90F4  plus.png
4A31152BCBD21B294E610FB0347462E516BFE1C8EC312399AB48469393D63EEB  readme.png
C377E8820CB42C203CF3B659DACCFC041F982C4D63121CD0396AE5AD15F6C01C  remove.png
D83A5F0CF518BC87FA415703DE508B214CE8CFD5DD39365CF7626C8A08A2B8E4  script_c#.png
3A98D7682D4C1CC168B80A7726521FAF679FDAE00914F441ABE1641326D042A4  shader_frag.png
08DC2B99D63215D563C8A788D854E9CA4DF80AD55A2CFCEC2782729BC2A3B96B  shader_hlsl.png
70B4014C7A1146F9BCC6ACB82293F8A54F54D868A66E65B9E4A26800482604C2  shader_vert.png
14F31BC52014B76DEEB194CF42701C77A524984DDDA920D2D14CC65EB2199835  tool_move.png
F4269D8A0F796EF6F1324DA689A4E688F2BC3966A36F75E17450E11E95648BA5  tool_none.png
447A7AC0E740427DF7714F5A12DBF8122BB507EC9186E9D11349904001D5D8E5  tool_rotate.png
D2A1DEC9FFC15C251B2D7E6EE2EB2006C8F991A6EE2E6E57C35F47F9B2741E71  tool_scale.png
864E55CF9BBA0625C7EF28CA9D8650A46C6431762CB5262781483B951513A62E  ui_button.png
F4EF81EAE10ED1BA63F216597CA353111EF10F2442A194B5AC6F12B845032E9E  ui_image.png
B58E1BC32CF768843980B8C3161729B3DAF98666860D78DA2408D8F4E1CA60DA  ui_text.png
91658988355F18A6D13CCC1A96D7FF89AF636AC7C29D42A9DFD0317FCE56EF90  warning.png
C0BBE9B96B99E801249A43296DF3AFB88049965F44EDBC751A7A0E6722E48785  components/component_audiolistener.png
5F56129D24B85F01D5D47CF61926EEECC58AD18D0E8B8B88F2DF4F443B3C97D1  components/component_audiosource.png
E97E3757411025B0C9CB848C2B1DBBA4B5FF2C7D76818A7DCF2ADC1F0D4D74F5  components/component_boxcollider.png
5544D4CF86AC7BC2FE763631B358C1E163DB9759461F777E2C37A54388BAB8DA  components/component_camera.png
A3C1DF75E70DEAE687D2464D183E5BD6ADBFCAEF9489B0C84C30962751FECFD4  components/component_capsulecollider.png
4D555673BC1653E3093C18CD46A3F0F26F063BE22E0116F6A2CD226A8442FA94  components/component_collider.png
E9E75992803EFB7FF248B17747CACA686334C54A893628B33BF5D470D5D9EC37  components/component_light.png
67C5EED24C246BBFB7BF3DDBCF1B06EC57224785048CD6721C8C2BCF4F8F2B4F  components/component_meshcollider.png
13B2016931D5B42D21E5F3D315A1924864AA80820D650B178E753069619EFB73  components/component_meshrenderer.png
1E5B8B4519C7EA990449834906E03B075F055763E01E059081D8D918B6591EAC  components/component_rigidbody.png
7F6DF10B0D40F2DB9BFB69AB4D0028D075E372C918DA9D81EFA78612F4E2C6A3  components/component_script.png
4C58D50E6DF47D5279CFD931D95E617C9C37BA80EAEA666133558A35FE3B2786  components/component_skeletalanimator.png
90EB745535152E7277AB539D969F31835C07E62345F952D11766EE4A2731CCC5  components/component_skinnedmeshrenderer.png
9D86A5E4DEED12FCF4AFEA0B1BB14FD63E24E1115A81085D957ACF13A111BD2D  components/component_spherecollider.png
9B8C9D475276ED95EF8A889B8738784AF3D8284DCE5E38431D545B3EA931BAC2  components/component_spiritanimator.png
74BC34ADF06A94C0E58A9A70AD3E9DA575040F8295093C40174EC6F4641C3973  components/component_spriterenderer.png
1FA4125F1D6C143C9008C7ECCE63234BDB2FB4BE67E86643999BD526D747579D  components/component_transform.png
916C1DF7D288980627DA9D3BCF988C45029E9CC8A09AF34698916523BF512354  components/component_uibutton.png
809674DC437E923AE4ED27D2228F1CABB9B1E8659E007B00E9F4E2F6B8D8D111  components/component_uicanvas.png
3CA8A7856D4CDD3B2A93E709068D599125232C4ABE259E9602E1FA489500A9C5  components/component_uiimage.png
867EA1ECBC15DFEC9C6B6AA31DD4D7225E82B757159ABC20D0F32EB46522DD6B  components/component_uitext.png
```
