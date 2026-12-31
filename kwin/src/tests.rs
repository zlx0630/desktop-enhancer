use super::*;

fn rect(x: f64, y: f64, width: f64, height: f64) -> Rect {
    Rect {
        x,
        y,
        width,
        height,
    }
}

#[test]
fn margins_move_before_shrinking_and_respect_minimum() {
    let area = rect(-1914., 44., 1908., 1030.);
    let over = rect(-1902., 44., 1908., 1030.);
    assert_eq!(fit(over, area, 1., 1.), area);
    assert_eq!(fit(rect(-1918., 41., 1919., 1033.), area, 1., 1.), area);
    assert_eq!(fit(over, area, 1910., 1.), Rect::default());
    assert_eq!(
        fit(rect(-1950., 44., 1908., 1030.), area, 1., 1.),
        Rect::default()
    );
    assert_eq!(fit(area, area, 1., 1.), Rect::default());
}

#[test]
fn padding_protects_manual_overrides() {
    let options = Options {
        gap: 5,
        previous_gap: 8,
        tiling: true,
        follow_pointer: true,
        raise_on_move: true,
        fit_margins: true,
        split_pill: true,
    };
    for old in [0., 4., 6., 8.] {
        assert_eq!(padding(&options, old), 5.);
    }
    assert_eq!(padding(&options, 12.), 12.);
    assert_eq!(padding(&options, 7.), 7.);
}

#[test]
fn seams_match_same_output_in_both_orders() {
    let left = Frame {
        area: rect(-500., 25., 240., 540.),
        output: 0,
        tiled: true,
    };
    let right = Frame {
        area: rect(-254., 25., 240., 540.),
        ..left
    };
    let s = lines(&[left, right], 6);
    assert_eq!(s, lines(&[right, left], 6));
    assert_eq!(s.len(), 1);
    assert!(s[0].vertical);
    assert_eq!(hit(&s, -257., 220.), 0);
    assert_eq!(hit(&s, -257., 32.), -1);
    assert_eq!(hit(&s, -246., 245.), -1);
    assert!(lines(&[left, Frame { output: 1, ..right }], 6).is_empty());
    let popup = Frame {
        area: rect(-265., 120., 340., 240.),
        tiled: false,
        ..right
    };
    assert!(lines(&[left, right, popup], 6).is_empty());
    assert_eq!(lines(&[popup, left, right], 6), s);
}

#[test]
fn title_transfer_requires_overlap_and_single_destination() {
    let frame = rect(0., 0., 300., 300.);
    assert!(!overlaps(frame, rect(300., 90., 100., 100.)));
    assert!(overlaps(frame, rect(299., 90., 100., 100.)));
    assert!(bridge_desktops(2, true, 1, true, true));
    assert!(!bridge_desktops(2, true, 2, true, true));
    assert!(!bridge_desktops(2, false, 1, true, true));
    assert!(!bridge_desktops(2, true, 1, true, false));
    assert!(!bridge_desktops(2, true, 1, false, true));
    assert!(!bridge_desktops(3, true, 1, true, true));
}
