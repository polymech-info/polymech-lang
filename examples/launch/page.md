---
title: Launch kit
product: Tanit Media Toolbox
language: en
audience: Video creators
ai:
  blocks:
    brief:
      format: json
    hero:
      aspect: "16:9"
    poster:
      aspect: "9:16"
      source: "@hero"
    clip:
      start_frame: "@poster"
      aspect: "9:16"
      duration: 5
    narration:
      voice: narrator
---

# @document.title

```ai brief
Create a campaign brief for @product, targeting @audience.
Write in @language. Return headline, description,
visual_direction and narration.
```

## @brief.headline

@brief.description

```image hero
Illustrate @brief.visual_direction.
```

```image poster
Adapt @hero into a vertical promotional poster.
```

```video clip
Animate @poster with a gentle camera push-in.
```

```speech narration
@brief.narration
```

```ai captions
Write short social captions using @brief.description.
```
